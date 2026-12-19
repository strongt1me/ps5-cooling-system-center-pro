# PS5 Cooling & System Center – Pro v2.15.2

## Highlights
- **Fixed: the console could switch off when the fullscreen app was closed** while Kraken Mount ran in the app.
- **Kraken Mount 0.6.0 is built in**, with network shares on its own page and a faster start with PS4 fake installs.
- **NTFS sticks stay safe:** the app's file manager and a Kraken Mount sent by hand never write to one stick at the same time.

## Fixes
- **The console switched off when the fullscreen app was closed:** while ShadowMountPlus does not run, Kraken Mount also searches `homebrew` and makes an entry for the app's tiles too. When the app later started Kraken Mount while one of its tiles was open – the usual way, because the fullscreen app starts the app and the app starts Kraken Mount – Kraken Mount took the open tile over. When the tile was closed it also unmounted the tile's program folder, which belongs to the system, and the console switched off. The app now removes these entries before every start of Kraken Mount and once a minute while ShadowMountPlus runs beside it. Kraken Mount's games and their other entries stay as they are. The part of Kraken Mount involved is the same since 0.5.1, so earlier versions of the app could run into this as well.

## Third-party components
- **Kraken Mount 0.6.0** (quer3q) replaces 0.5.1. New according to its release: network storage (SMB, FTP and NFS shares and a paired Dump Forge) on its own page, its own NTFS driver for USB drives, a warning about official updates over fake-signed games, `/data` and drives also for installed FPKGs without AMPR EMU NG, cleaning up the sandbox after a game, and a faster start with PS4 fake installs. The app's changes to it stay as they were.

## Improvements
- **NTFS stays with the app's file manager:** two drivers writing to one stick can break its file system. The app's copy of Kraken Mount therefore does not recognise NTFS; this also holds for a copy fetched with "Load new version from GitHub". A later version that recognises NTFS differently is not used.
- **A Kraken Mount 0.6.0 or later sent by hand:** while it runs, the app leaves the NTFS drives to it and shows none; the browser and the fullscreen app say so under the places of the file manager. After it has ended, the drives come back within a few seconds.
- **A file manager job at that moment:** a job that writes to an NTFS stick (also moving from there and deleting) stops at once and names the reason; an upload to it stops at the next block and leaves nothing behind. A job that only reads from the stick keeps it until the end – before, copying several entries failed at the second one with "… is no longer there."

## Notes
- **Updating:** "Update now" in the app is enough (from v2.8.0 on). Otherwise send the new ELF to port 9021 and copy the tiles FAKE86921 and FAKE86922 from this release again (the fullscreen app must be closed for that), then reload an open web page once.
- **Tried on the console (firmware 12.00):** before the fix, closing the fullscreen app switched the console off twice in a row. With it, Kraken Mount no longer takes the tile's program folder, and the console stayed on in three runs: with ShadowMountPlus, without it, and in the usual start through the fullscreen app. Copying from an NTFS stick while a Kraken Mount was sent by hand ran to the end; copying to the stick stopped and left nothing behind.

## Downloads
| File | What it is for |
|---|---|
| `PS5_Cooling_System_Center_v2.15.2.elf` | The main program (send it to port 9021) |
| `FAKE86921.zip` | Fullscreen tile: copy the folder to `/data/homebrew/` |
| `FAKE86922.zip` | Browser tile: copy the folder to `/data/homebrew/` |
| `LIESMICH.txt` | Instructions (German) |
| `payload-manager.json` | List for itsPLK's Payload Manager: enter `https://github.com/strongt1me/ps5-cooling-system-center-pro/releases/latest/download/payload-manager.json` as the source, and it downloads the app from GitHub (with a SHA-256 check) |

## Thanks
To everyone whose work is in the app or makes it possible – the full list is in the app under "Credits" or Profile → Thanks. Especially:
- **quer3q** for Kraken Mount, AMPR EMU NG and Dump Forge,
- **ItsBlurf** for BFpilot, the model for the browser over the whole TV, and **owendswang** for the idea,
- **drakmor** for ShadowMountPlus,
- **BlackBearReloaded** for the ProsperoStore and ps5-homebrew-ui, on which the fullscreen app is built,
- **itsPLK** for the Payload Manager,
- **PSBrew** for MkPFS,
- **abcde6543** for PS5-NTFS-BROWSER,
- **John Törnblom** and the contributors of the PS5 payload SDK.

And to the testers who report bugs, send their logs and try test builds.

**Full Changelog**: https://github.com/strongt1me/ps5-cooling-system-center-pro/compare/v2.15.1...v2.15.2
