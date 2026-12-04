# PS5 Cooling & System Center – Pro v2.5.2

## Highlights
- **USB drives get no command any more without a switch of their own:** The temperature query to USB drives (since v2.4.0) now hangs on the new extra query **"USB drive temperature"** (System → Extra queries, in the browser and in the fullscreen app). It is off after the update. "Full", the diagnostics buttons and an imported profile do not switch it on.

## Improvements
### Eject
- **Why:** A tester on firmware 4.03 has reported crashes when ejecting a USB SSD since v2.4.0; a USB stick ejects fine. The cause is not proven. The temperature query is the only new access to a USB device since v2.3.2. Up to v2.5.1 it went out with "Drive telemetry", and "Preset Full", "Diagnostics 10 min" and an imported profile switched that on as well.
- Without the new switch the app sends no command to any USB drive, as before v2.4.0. The "Drive telemetry" card then says that the query is off. The temperature of the M.2 expansion stays with "Drive telemetry".
- The disc watcher does not ask the disc drive while a USB drive is being ejected and for a minute after it.
- The search for NTFS drives does not open a disk the console has ejected until it is unplugged or mounted again.
- Before every eject the log says how often the app has asked USB drives for their temperature, and when it last did.

## Notes
- **If you still want to see the temperature of USB drives,** switch on "Drive telemetry" and "USB drive temperature". If the console crashes when ejecting, leave the new switch off.
- **Tried on the Slim (FW 12.00, ShadowMountPlus running):** Without the switch no USB drive got a command. With the switch a USB SSD reported 44 °C; it was then ejected without a crash. This version has not been tried on firmware 4.03.
- Send the new ELF to port 9021 and copy the tiles FAKE86921 and FAKE86922 from this release again (the fullscreen app must be closed for that). After that, reload an open web page once.

## Downloads
| File | What it is for |
|---|---|
| `PS5_Cooling_System_Center_v2.5.2.elf` | The main program (send it to port 9021) |
| `FAKE86921.zip` | Fullscreen tile: copy the folder to `/data/homebrew/` |
| `FAKE86922.zip` | Browser tile: copy the folder to `/data/homebrew/` |
| `LIESMICH.txt` | Instructions (German) |
| `payload-manager.json` | List for itsPLK's Payload Manager: enter `https://github.com/strongt1me/ps5-cooling-system-center-pro/releases/latest/download/payload-manager.json` as the source, and it downloads the app from GitHub (with a SHA-256 check) |

## Thanks
To everyone whose work is in the app or makes it possible – the full list is in the app under "Credits" or Profile → Thanks. Especially **drakmor** for ShadowMountPlus, through which the app ejects USB drives, **quer3q** for Kraken Mount, Dump Forge and AMPR EMU NG, **abcde6543** for PS5-NTFS-BROWSER, **gasb07** for PS4Mount, **itsPLK** for the Payload Manager, and **John Törnblom** and the contributors of the PS5 payload SDK. And to the testers who report crashes.

**Full Changelog**: https://github.com/strongt1me/ps5-cooling-system-center-pro/compare/v2.5.1...v2.5.2
