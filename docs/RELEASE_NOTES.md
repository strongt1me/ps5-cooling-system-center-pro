# PS5 Cooling & System Center – Pro v2.3.2

## Highlights
- **The two open points of v2.3.1 are tried on the console.** v2.3.1 named two blocks as not tried on a console: PS4 games on an extended storage, and the AMPR index of an image with packs. Both were tried on the Slim, and both hold.
- **AMPR index: an image with packs says so at once.** For an image whose game lies in LZ4 or zstd packs, the button to build the index is greyed out and names the reason. Before, the job started and was refused only after ShadowMountPlus had mounted the image for writing. The text now names the way that exists for an image: first "Unpack into a folder", then unpack the packs there.

## Fixes
- A failed AMPR index or APR-EMU job leaves a line in the log; it used to show the start and then nothing.

## Notes
- **AMPR index, on the Slim:** a test copy of a PS5 game was written as an exFAT image with LZ4 packs and as one with zstd packs. Rebuilding the index was refused for both, and the index in the image stayed as it was. With this version the plan refuses at once, without mounting the image (tried with the zstd image); an image without packs can still be built.
- **PS4 game on the M.2, on the Slim:** a PS4 game (1.9 GB) was moved to the M.2 in the PS5 menu while its package lies on a USB drive. PS4Mount leaves the package alone ("installed on the console"), registers nothing over the installed game, and its search does not walk into the console's own folder on the M.2. The game stays installed and can be started.
- **Not tried:** a USB extended storage (`/mnt/ext0`); none was at hand. The app treats it like the M.2.
- **Tested on the PC:** 51 host tests with the fan simulation. The fullscreen app is unchanged since v2.3.1.
- Send the new ELF to port 9021 and copy the tiles FAKE86921 and FAKE86922 from this release again (the fullscreen app must be closed for that). After that, reload an open web page once.

## Downloads
| File | What it is for |
|---|---|
| `PS5_Cooling_System_Center_v2.3.2.elf` | The main program (send it to port 9021) |
| `FAKE86921.zip` | Fullscreen tile: copy the folder to `/data/homebrew/` |
| `FAKE86922.zip` | Browser tile: copy the folder to `/data/homebrew/` |
| `LIESMICH.txt` | Instructions (German) |
| `payload-manager.json` | List for itsPLK's Payload Manager: enter `https://github.com/strongt1me/ps5-cooling-system-center-pro/releases/latest/download/payload-manager.json` as the source, and it downloads the app from GitHub (with a SHA-256 check) |

## Thanks
To everyone whose work is in the app or makes it possible – the full list is in the app under "Credits" or Profile → Thanks. Especially **quer3q** for Kraken Mount, Dump Forge and AMPR EMU NG, **itsPLK** for the Payload Manager, **drakmor** for ShadowMountPlus, **abcde6543** for PS5-NTFS-BROWSER, **gasb07** for PS4Mount, and **John Törnblom** and the contributors of the PS5 payload SDK.

**Full Changelog**: https://github.com/strongt1me/ps5-cooling-system-center-pro/compare/v2.3.1...v2.3.2
