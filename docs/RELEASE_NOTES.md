# PS5 Cooling & System Center – Pro v2.2.0

## Highlights
- **Install packages without a network connection.** Without a network the console's installer cannot read from `127.0.0.1`, and an install failed with `0x80B21121`. Now a package that is one whole file on a drive is handed over by its path and the console reads it itself. The PS5's own notifications show the progress; the app watches for the end and confirms the result in the console's list. Web and fullscreen.
- **Licence-only DLC with Dump Forge 0.6.1.** A licence-only DLC of a game with an icon was greyed out, because Dump Forge 0.6.1 packs the game's icon into it and then rejects the package (the fix, quer3q/ps5-dump-forge#86, is not released yet). The app now builds such a DLC from a small helper folder that holds only the game's `dlc_emu.ini` and `param.json`, and removes the folder afterwards.
- **Two full checks of the fullscreen and web app**, with every finding fixed – among them an empty 24-hour history after the console was switched off, a cancelled copy that could delete someone else's file, and a dump that could never be deleted after a crash.

## What's new
- **Long-term history:** where the console was off, the line stops, a dashed line marks the gap, and the time range says "with one gap".
- **Payload list:** Kraken Mount and Dump Forge show with their names and versions instead of "payload.elf".
- **Replace a dump:** the old dump stays aside until the new one is finished, and comes back when the new one fails or is cancelled.

## Fixes
- **History:** the 24-hour history, the cooling health record and the play time are written to the drive before the old file is replaced (a console switched off right after a save came back with an empty history). Clock changes after the start no longer mix up the order.
- **Install without a network:** a lost install helper is replaced; "playable" without figures, a task the console no longer names and the deadline end the wait correctly. An end the app could not confirm says "done, not verified" and asks to remove the drive only after the PS5's notification. The queue offers no "Cancel" for such an install.
- **File manager:** a copy is written under a temporary name and only gets its real name at the end; cancelling no longer touches a file of the same name that someone else created. Fullscreen keeps the clipboard until the paste job really starts.
- **Dumps:** a dump left "running" by a crash can be deleted, and a dump laid aside for it comes back; deleting is refused while a dump runs (the button is hidden then) or while its game runs. Dump folders are no longer created on the system partition when a stick is pulled.
- **Convert:** "Original afterwards: delete" never deletes an original whose links the image or package leaves out – also with more than four games in the queue.
- **Save data:** deleting uses only the backup drive the question named; a changed drive asks again.
- **Kraken Mount games** (from a `.pkg` or from the folder Kraken-Games) get Kraken Mount's reason instead of "not known" or "unpack into a folder".
- **Web:** after a question the button that opened it gets the focus back; the file pickers can be reached with Tab and opened with Enter; the install note no longer says a network is required.
- **Fullscreen:** the paused log keeps its line; long reasons on the package page fit the card; texts translated that stayed German.
- **Kernel log:** without a picture (TV off) the app no longer reopens the video output every 5 s; the core clocks are shown in the right order.

## Notes
- **On the console:** the Slim and the Pro ran this state. Installing without a network was tried twice with a PS4 package from USB (18 s, confirmed by the console); a PS5 package without a network was not tried. The licence-only DLC through the helper folder was built on the Slim from a test copy of a real game. Replacing a dump, deleting during a dump, and deleting an unfinished dump were tried on the Slim with ASTRO's PLAYROOM.
- **Tested on the PC:** 51 host tests with the fan simulation, 407 tests of the fullscreen app, browser checks in three languages, two rounds of independent review.
- Send the new ELF to port 9021 and copy the tiles FAKE86921 and FAKE86922 from this release again (the fullscreen app must be closed for that). After that, reload an open web page once.

## Downloads
| File | What it is for |
|---|---|
| `PS5_Cooling_System_Center_v2.2.0.elf` | The main program (send it to port 9021) |
| `FAKE86921.zip` | Fullscreen tile: copy the folder to `/data/homebrew/` |
| `FAKE86922.zip` | Browser tile: copy the folder to `/data/homebrew/` |
| `LIESMICH.txt` | Instructions (German) |
| `payload-manager.json` | List for itsPLK's Payload Manager: enter `https://github.com/strongt1me/ps5-cooling-system-center-pro/releases/latest/download/payload-manager.json` as the source, and it downloads the app from GitHub (with a SHA-256 check) |

## Thanks
To everyone whose work is in the app or makes it possible – the full list is in the app under "Credits" or Profile → Thanks. Especially **quer3q** for Kraken Mount, Dump Forge and AMPR EMU NG, **itsPLK** for the Payload Manager and ps5-pkg-manager (which showed the way to installing without a network), **drakmor** for ShadowMountPlus, **abcde6543** for PS5-NTFS-BROWSER, **gasb07** for PS4Mount, and **John Törnblom** and the contributors of the PS5 payload SDK.

**Full Changelog**: https://github.com/strongt1me/ps5-cooling-system-center-pro/compare/v2.1.0...v2.2.0
