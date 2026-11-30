# PS5 Cooling & System Center – Pro v2.3.0

## Highlights
- **Kraken Mount web interface in one click.** The KrakenMount tab now has a "Kraken Mount web interface" button at the top, next to "Search now", which opens Kraken Mount's own page (port 8097: settings, search folders, games). In the fullscreen app it is in the Triangle menu of KrakenMount and opens the page in the console's browser. Greyed out while Kraken Mount does not run.
- **The media tile comes back.** Someone who only sends the ELF gets a simple media tile once. If that tile was deleted in the PS5 menu, the app never put it in again – the note `tile-auto` had to be deleted by hand. Now the app sees at start that the tile is gone and puts it in again a minute later.

## Fixes
- The sentence the payload store shows before its list is loaded stayed German in every language; it is translated now.

## Notes
- **On the console:** the Slim and the Pro ran this state. The button opens Kraken Mount's page on both (port 8097 answers). The media tile was tried on the Pro: put in, deleted in the PS5 menu, ELF sent again – back after a minute. In the fullscreen app the menu entry opens Kraken Mount's web interface in the console's browser as well (tried on the console).
- **Tested on the PC:** 51 host tests with the fan simulation, 407 tests of the fullscreen app.
- Send the new ELF to port 9021 and copy the tiles FAKE86921 and FAKE86922 from this release again (the fullscreen app must be closed for that). After that, reload an open web page once.

## Downloads
| File | What it is for |
|---|---|
| `PS5_Cooling_System_Center_v2.3.0.elf` | The main program (send it to port 9021) |
| `FAKE86921.zip` | Fullscreen tile: copy the folder to `/data/homebrew/` |
| `FAKE86922.zip` | Browser tile: copy the folder to `/data/homebrew/` |
| `LIESMICH.txt` | Instructions (German) |
| `payload-manager.json` | List for itsPLK's Payload Manager: enter `https://github.com/strongt1me/ps5-cooling-system-center-pro/releases/latest/download/payload-manager.json` as the source, and it downloads the app from GitHub (with a SHA-256 check) |

## Thanks
To everyone whose work is in the app or makes it possible – the full list is in the app under "Credits" or Profile → Thanks. Especially **quer3q** for Kraken Mount, Dump Forge and AMPR EMU NG, **itsPLK** for the Payload Manager, **drakmor** for ShadowMountPlus, **abcde6543** for PS5-NTFS-BROWSER, **gasb07** for PS4Mount, and **John Törnblom** and the contributors of the PS5 payload SDK.

**Full Changelog**: https://github.com/strongt1me/ps5-cooling-system-center-pro/compare/v2.2.0...v2.3.0
