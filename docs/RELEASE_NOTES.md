# PS5 Cooling & System Center – Pro v2.9.0

## Highlights
- **New area "Emulators"** (browser and fullscreen app): download, start, update and delete the emulators of the ProsperoStore catalog. ShadowMountPlus puts the tile on the Home screen.
- **Downloads start much faster** in networks that block public DNS servers: a 1 MB download took 10.6 s before and takes 1.5 s now.
- **Dump Forge 0.6.3.**
- **Nothing about ejecting a drive has changed.**

## New
### Emulators (browser and fullscreen app)
- The list comes from the [ProsperoStore](https://prosperostore.net) catalog (category "emulators"). The catalog is signed, every download is checked against its SHA-256 checksum and size.
- Choose where it goes: internal SSD, M.2 or USB (folder `homebrew`). An interrupted download continues where it stopped.
- Start it from its tile or from the page. **Delete** asks first; the tile and the folder go, including games and saves inside that folder.
- **Update** keeps your own files in the emulator folder (games, saves). The previous version stays until the next update.
- A drive with a running or downloading emulator is not ejected.
- Fullscreen app: L2 / R2 page through the list.
- **Needs ShadowMountPlus.** The emulators belong to their developers; the app only downloads what the catalog lists.

## Improvements
- **Downloads:** the app asks all DNS servers at once instead of one after another (emulators, payload store, app update, developer pictures).
- **Install packages:** 22 more installer error codes are shown in plain text.
- **Fullscreen app:** notices are no longer cut off (up to ten lines, up to 15 seconds), for example why a drive is not ejected.
- **Dump Forge 0.6.3:** packages contain `fakelib/libScePlayGo.sprx` again (0.6.2 left it out and some packages did not start; whether they start with 0.6.3 is not yet confirmed on a console), and a `.bin` directly in the game folder is fake-signed like `eboot.bin`. The app's own fake signing does the same.
- **Manual:** a section about using the app together with etaHEN (only one program should control the fan).

## Bug fixes
- **Media tile:** if it is not created because another title still waits to be registered, the notification now says so in one line, with the title ID.
- Start notifications about fan control, port and tile fit into one line, so the notification list of the console shows them whole.

## Notes
- **Eject:** ejecting and the eject buttons are unchanged.
- **Updating:** from v2.8.0 on, "Update now" in the app is enough. Otherwise send the new ELF to port 9021 and copy the tiles FAKE86921 and FAKE86922 from this release again (the fullscreen app must be closed for that), then reload an open web page once.
- **Tried on the console (firmware 12.00):** downloading, starting, updating and deleting an emulator, including an update with own files and a cut-off update (the files stayed); the stick is not ejected while an emulator runs from it; Dump Forge 0.6.3 built an FPKG.
- **Only tried on the PC:** leaving a folder alone that holds another program, and the note about files that could not be carried over after an update.

## Downloads
| File | What it is for |
|---|---|
| `PS5_Cooling_System_Center_v2.9.0.elf` | The main program (send it to port 9021) |
| `FAKE86921.zip` | Fullscreen tile: copy the folder to `/data/homebrew/` |
| `FAKE86922.zip` | Browser tile: copy the folder to `/data/homebrew/` |
| `LIESMICH.txt` | Instructions (German) |
| `payload-manager.json` | List for itsPLK's Payload Manager: enter `https://github.com/strongt1me/ps5-cooling-system-center-pro/releases/latest/download/payload-manager.json` as the source, and it downloads the app from GitHub (with a SHA-256 check) |

## Thanks
To everyone whose work is in the app or makes it possible – the full list is in the app under "Credits" or Profile → Thanks. Especially:
- **BlackBearReloaded** for the ProsperoStore, whose catalog and rules the "Emulators" area follows, and for ps5-homebrew-ui, on which the fullscreen app is built,
- the **developers of the emulators**,
- **drakmor** for ShadowMountPlus,
- **quer3q** for Kraken Mount, Dump Forge and AMPR EMU NG,
- **itsPLK** for the Payload Manager,
- **PSBrew** for MkPFS,
- **abcde6543** for PS5-NTFS-BROWSER,
- **gasb07** for PS4Mount,
- **John Törnblom** and the contributors of the PS5 payload SDK.

And to the testers who report bugs, send their logs and try test builds.

**Full Changelog**: https://github.com/strongt1me/ps5-cooling-system-center-pro/compare/v2.8.0...v2.9.0
