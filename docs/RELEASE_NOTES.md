# PS5 Cooling & System Center – Pro v2.5.4

## Highlights
- **Update a payload without a detour:** A newer version replaces the existing one, on "Import from PC" (browser) and when copying from a USB drive to the internal storage (browser and fullscreen app). The app asks first and shows size and date of both versions.
- **The file manager asks before it sends:** If a name is already taken in the destination, the question (Replace, Keep both, Skip, Cancel) comes at once and not after the whole file was uploaded.
- **FAT32 drives are recognised:** A file of 4 GiB or more is refused before anything is written, instead of breaking off at the limit halfway through.
- **Nothing about ejecting a drive has changed.**

## New
### Payloads
- **Import from PC:** If the name is taken in the payload folder, "Replace payload?" appears with size and date of both files, the profiles the payload is part of, and a note when it is running right now (it goes on running unchanged, the new version counts from its next start). The old file stays whole until the new one is there completely. What is not a startable ELF replaces nothing.
- **From USB to internal storage:** If the name already lies in the internal storage, the button reads "Replace in internal storage" (fullscreen app: Square button "Replace internally") and asks the same way.

### File manager
- A part file that an upload left behind on a pulled drive is removed by the app as soon as the drive is plugged in again.
- A FAT32 drive is shown as FAT32 in the drive lists. A drive that cannot be checked yet shortly after an eject is shown as "exFAT/FAT32?"; files of 4 GiB or more then wait or are refused with "try again in a minute".

## Improvements
- **4 GiB limit of FAT32:** The console mounts FAT32 through its exFAT driver, so the app took such drives for exFAT. It now reads the first sector of a drive once per plugged-in drive. Upload, copy, move, convert, unpack, dump and "Original afterwards" refuse a file of 4 GiB or more beforehand.
- **Dumping:** A refused dump no longer leaves an empty folder behind.
- **"Disc" tab:** Row and button follow the running game; the fullscreen app offers "Start dumping" after a finished dump as well.
- **Fullscreen app:** The X button on the game that already runs brings it to the front.
- **Log:** Without ShadowMountPlus the app wrote a warning every 10 seconds while the fullscreen app was open. Fixed.
- **Changing the port of the web interface:** The page names the new address instead of losing the connection without a word.
- **Profile suggestions:** The thresholds (20 % of the time above the target, 20 fan jumps per hour) were checked and stay.

## Fixes
### Browser
- "Skip" on an upload no longer sends the file to the console first.
- A write error in the middle of an upload (no space, drive gone) shows the reason instead of "The connection broke off", and the file is not sent a second time.
- Deleting large folders, games and backups: the page waits long enough for the start (120 instead of 8 seconds).
- A folder dragged in lands in the folder it was dragged onto. A file dragged next to the list is no longer opened by the browser itself.
- "Stop diagnostics" restores the extra queries correctly, also with "USB drive temperature" switched on.
- Restoring a save asks the console before the ZIP is sent.
- Copy with "Original afterwards: Move" shows the result of the copy; "Cancel copy" no longer cancels the move of the original.
- Settings are read again when the page changes (a change made in the fullscreen app stayed invisible otherwise).
- Also: conversion queue, "Disc" tab after a hidden browser tab, fan self-test, PS4Mount "Updates", night mode display, user name with umlauts.

### Fullscreen app
- **The focus follows the entry, not the row number:** In "Games", "Kraken-Games", "Packages" and "PS4 PKG from USB" another entry could stand under the focus after the list was rebuilt; the X button then hit another game or package.
- Settings show what is in force again after a save was refused.
- Payload profiles: a second save shortly after the first no longer discards the first.
- The history names dumps, disc images and further jobs.

### Console
- The question before an upload and the upload itself answer alike (broken or too long name, folder of the same name).
- Names of 240 to 255 bytes can be uploaded, edited and addressed.
- Moving between two drives deletes the original also when its time stamp lies before the console's clock.

## Notes
- **Eject:** The eject procedure and the eject buttons are unchanged. Two new accesses to drives keep its rules: removing the part file and reading the first sector for the FAT32 detection. Both go through the drive gate, rest during an eject and in the minute after it, and an eject that begins waits for them.
- **Ejecting without ShadowMountPlus** now also works on firmware 12.00: tried on the Slim, with a FAT32 stick from the browser and with a USB SSD from the fullscreen app.
- **Without ShadowMountPlus and without Kraken Mount** nothing from `/data/homebrew` starts, the app's two tiles included. The web interface on a PC or phone keeps working.
- **Tried on the Slim (firmware 12.00):** replacing a payload (browser and fullscreen app), the question before an upload, FAT32 detection, removing the part file, the dump without an empty folder, "Start dumping" after a finished dump, the log without ShadowMountPlus. The Pro received the same build; nothing was tried there specifically.
- **Not tried on a console:** a USB drive that comes back read-only (a host test covers it), and the thresholds of the profile suggestions. The two consoles measured not one second above the target in 34 sessions, so the thresholds were checked on simulated sessions.
- **Part files** after a crash of the console, leftovers of a copy in the file manager and NTFS drives are not cleaned up by the app on its own.
- Send the new ELF to port 9021 and copy the tiles FAKE86921 and FAKE86922 from this release again (the fullscreen app must be closed for that). After that, reload an open web page once.

## Downloads
| File | What it is for |
|---|---|
| `PS5_Cooling_System_Center_v2.5.4.elf` | The main program (send it to port 9021) |
| `FAKE86921.zip` | Fullscreen tile: copy the folder to `/data/homebrew/` |
| `FAKE86922.zip` | Browser tile: copy the folder to `/data/homebrew/` |
| `LIESMICH.txt` | Instructions (German) |
| `payload-manager.json` | List for itsPLK's Payload Manager: enter `https://github.com/strongt1me/ps5-cooling-system-center-pro/releases/latest/download/payload-manager.json` as the source, and it downloads the app from GitHub (with a SHA-256 check) |

## Thanks
To everyone whose work is in the app or makes it possible – the full list is in the app under "Credits" or Profile → Thanks. Especially **drakmor** for ShadowMountPlus, through which the app ejects USB drives, **quer3q** for Kraken Mount, Dump Forge and AMPR EMU NG, **abcde6543** for PS5-NTFS-BROWSER, **gasb07** for PS4Mount, **itsPLK** for the Payload Manager, and **John Törnblom** and the contributors of the PS5 payload SDK. And to the testers who report bugs, send their logs and try test builds.

**Full Changelog**: https://github.com/strongt1me/ps5-cooling-system-center-pro/compare/v2.5.3...v2.5.4
