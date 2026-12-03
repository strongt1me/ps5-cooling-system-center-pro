# PS5 Cooling & System Center – Pro v2.5.1

## Highlights
- **Startup profile after 5 s instead of 25 s:** The payload profile marked as startup profile now runs about 5 seconds after the app has started (before: 25 seconds). If you start a game patch with it and then the game, you no longer have to wait. If a profile needs a longer wait, put a pause at its start with "Insert pause".

## Notes
- **Tried on the Slim (FW 12.00):** a startup profile with only a 1-second pause (it sends no payload). The web UI was up, and 5.0 s later the startup profile began.
- The 25 s were a precaution that was never measured. Kraken Mount has been started 5 s after the app since 17.11.2026 without trouble; the payload loader takes one file at a time, and the app retries when it is busy.
- Eject is unchanged from v2.5.0.
- Send the new ELF to port 9021 and copy the tiles FAKE86921 and FAKE86922 from this release again (the fullscreen app must be closed for that). After that, reload an open web page once.

## Downloads
| File | What it is for |
|---|---|
| `PS5_Cooling_System_Center_v2.5.1.elf` | The main program (send it to port 9021) |
| `FAKE86921.zip` | Fullscreen tile: copy the folder to `/data/homebrew/` |
| `FAKE86922.zip` | Browser tile: copy the folder to `/data/homebrew/` |
| `LIESMICH.txt` | Instructions (German) |
| `payload-manager.json` | List for itsPLK's Payload Manager: enter `https://github.com/strongt1me/ps5-cooling-system-center-pro/releases/latest/download/payload-manager.json` as the source, and it downloads the app from GitHub (with a SHA-256 check) |

## Thanks
To everyone whose work is in the app or makes it possible – the full list is in the app under "Credits" or Profile → Thanks. Especially **itsPLK** for the Payload Manager, whose idea of profiles with pauses and a startup profile the app uses, **drakmor** for ShadowMountPlus, **quer3q** for Kraken Mount, Dump Forge and AMPR EMU NG, **abcde6543** for PS5-NTFS-BROWSER, **gasb07** for PS4Mount, and **John Törnblom** and the contributors of the PS5 payload SDK.

**Full Changelog**: https://github.com/strongt1me/ps5-cooling-system-center-pro/compare/v2.5.0...v2.5.1
