# PS5 Cooling & System Center – Pro v2.5.0

## Highlights
- **Eject without ShadowMountPlus:** When no ShadowMountPlus is running, the app now ejects a USB drive itself. It makes the same checks as ShadowMountPlus 1.7beta12 (no running game is installed on the drive, no game is being switched, no other partition of the same disk is mounted, the drive is checked once more right before the request). It then sends the same request to the console as "Remove safely" in the console's own menu. That part is ShadowMountPlus's code (GPL-3.0). Before, Eject was refused without ShadowMountPlus 1.7beta10 or newer.
- **Quiet drives around an eject:** A tester reported a crash shortly after an eject with 2.4.0 on firmware 4.03. The most likely cause is the drive temperature query that came with 2.4.0. Now no drive gets a temperature command while any USB drive is being ejected and for one minute after. An eject also waits a few seconds after a temperature query, and Kraken Mount stops scanning the drives during the eject.

## Improvements
- A drive that does not answer a temperature query in time is left alone for 30 minutes (before: one minute), with a line in the log.
- Kraken Mount 0.4.4 stops scanning before the eject and starts again one minute later (at once if the eject is refused). A crash in between does not leave it off: the next start of the app turns it back on. If you turned scanning off in Kraken Mount yourself, it stays off.
- A folder of the drive that is mounted as a unionfs layer now counts as "in use".
- "Eject not possible" now appears only when ShadowMountPlus is running but is older than 1.7beta10 or does not answer. Update it or stop it: without ShadowMountPlus the app ejects by itself.
- Stopping Kraken Mount while an app tile is open: the message now names the tile and how to stop Kraken Mount from the phone or PC, instead of "A game is running".
- If the system UI refuses Turn off, the log says so before the app turns the console off directly (as for Rest Mode).
- Translations: the new power option messages are full sentences in six languages; the overheat protection messages and a few file manager lines were added.
- Manual and FAQ (seven languages), API documentation and third-party notices describe the eject without ShadowMountPlus.

## Notes
- **Tried on the Slim (FW 12.00):** ShadowMountPlus stopped, then a 62 GB USB stick ejected with the app. The console accepted the request and unmounted the stick in half a second; the kernel log shows the console's own unmount path. No crash, no drive errors. Kraken Mount's scanning was off during the eject and came back on by itself. ShadowMountPlus was started again afterwards.
- **Firmware 4.03 – confirmed:** The tester who reported the crash says that ejecting works again with v2.5.0. On firmware 12.00 the crash could never be reproduced; the quiet-drive measures aim at the most likely cause (a temperature command to the drive shortly before the eject).
- **Refused, not worked around:** The app does not eject by itself when a ShadowMountPlus is running that cannot eject (older than 1.7beta10) or does not answer, because its scanner watches the drives. It also refuses while images of a stopped ShadowMountPlus are still mounted under `/mnt/shadowmnt`. Start ShadowMountPlus again and eject there, or restart the console.
- **Tested on the PC:** host tests for the eject (133 checks), the drive temperature (137) and the drive gate (39); 409 tests of the fullscreen app; the firmware import check finds every import in all readable firmwares from 1.00 to 12.70.
- Send the new ELF to port 9021 and copy the tiles FAKE86921 and FAKE86922 from this release again (the fullscreen app must be closed for that). After that, reload an open web page once.

## Downloads
| File | What it is for |
|---|---|
| `PS5_Cooling_System_Center_v2.5.0.elf` | The main program (send it to port 9021) |
| `FAKE86921.zip` | Fullscreen tile: copy the folder to `/data/homebrew/` |
| `FAKE86922.zip` | Browser tile: copy the folder to `/data/homebrew/` |
| `LIESMICH.txt` | Instructions (German) |
| `payload-manager.json` | List for itsPLK's Payload Manager: enter `https://github.com/strongt1me/ps5-cooling-system-center-pro/releases/latest/download/payload-manager.json` as the source, and it downloads the app from GitHub (with a SHA-256 check) |

## Thanks
To everyone whose work is in the app or makes it possible – the full list is in the app under "Credits" or Profile → Thanks. Especially **drakmor** for ShadowMountPlus, whose eject code the app now uses when ShadowMountPlus is not running, **quer3q** for Kraken Mount, Dump Forge and AMPR EMU NG, **itsPLK** for the Payload Manager, **abcde6543** for PS5-NTFS-BROWSER, **gasb07** for PS4Mount, and **John Törnblom** and the contributors of the PS5 payload SDK.

**Full Changelog**: https://github.com/strongt1me/ps5-cooling-system-center-pro/compare/v2.4.1...v2.5.0
