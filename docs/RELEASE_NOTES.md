# PS5 Cooling & System Center – Pro v2.15.0

## Highlights
- **PS4 games with trophies:** the new format "PS4-PKG (with trophies) · for Kraken Mount" turns a PS4 game folder or image into a PS4 package. Started through Kraken Mount, the console registers the game's trophies, and "Trophy registration failed" no longer appears.
- **Dump Forge 0.7.0 with AMPR EMU NG 0.5.4:** the app's own build adds the trophy entries to PS4 packages and puts the newest AMPR EMU NG straight into images with packs.
- **Browser app over the whole TV:** in the console's browser the Square button switches between the window and the whole TV, also after rest mode.
- **The console no longer stays dark after "Restart"** when the app was started many times since power-on.

## New
### PS4 packages with trophies
- Convert → **"PS4-PKG (with trophies) · for Kraken Mount"** for PS4 folders and images. Dump Forge writes an uncompressed PS4 package with the game's trophies to target B (`Kraken-Games`, any drive), and Kraken Mount sets it up without installation.
- "Original afterwards" suggests **Move** while Kraken Mount runs, because Kraken Mount only takes the package when the original is no longer registered anywhere. Right after that the app has Kraken Mount search again.
- The plan greys out "PS4-PKG" with the reason for a PS4 update, an add-on, a PS2 classic or anything else that is not a regular PS4 game. Before, Dump Forge only refused after the start.
- The bars: "Write" counts the game files only and runs to 100 %; "Check" shows the read-back of the package.

### Browser app in full screen
- **Square button:** in the console's browser it switches between the window and the whole TV; the page stays as it is. In the window it sits in the browser's bottom bar next to Triangle and Options.
- **"Full screen" / "Window" button** at the top right switches as well and opens the same tab again. In full screen the page uses the width (six game cards in a row instead of four).
- **Open in full screen** (System → More settings, off by default, in both apps): the tile opens the browser app over the whole TV right away.
- For this the app changes a few values in the console's running menu, in memory only; after a restart everything there is as before. On a firmware whose menu it does not know, it changes nothing and the page opens as before. Model: BFpilot (ItsBlurf), idea: owendswang.

### Dump Forge 0.7.0
- **Embedded 0.6.4 → 0.7.0**, again as the app's own build; it now only adds the trophy entries for PS4 packages, everything else is 0.7.0.
- **New in 0.7.0 according to its release:** PS4 games as a source, a PS4 update merged into its game, update packages for PS5 games, a tab for installing, keys for DLC licences and a queue that can be held.
- **Held queue:** if someone holds the queue on Dump Forge's own page, a job of the app waits and says why. The note goes away as soon as the queue runs again.
- **AMPR EMU NG 0.5.4 inside Dump Forge:** the 0.7.0 release brings 0.5.1; the app's build brings 0.5.4, so images with packs get it straight from Dump Forge.

### AMPR EMU NG 0.5.4
- **Embedded 0.5.4 and 0.5.3** (normal and debug each); 0.5.2 is removed. Pack and index formats are unchanged.
- **New in 0.5.4 according to its release:** a game stayed on a black screen as an installed FPKG because its files carry no date; AMPR EMU NG now gives such files a valid date.
- Kraken Mount still brings 0.5.3 itself; the app puts its 0.5.4 into Kraken Mount's folder before every start, also without internet.

### Fullscreen app: the same as in the browser
- **Dump DLC only** (Disc, Triangle button, while the game runs), **Remove originals …**, **Open path** (actions of a game, opens the file manager) and **All … packages of this title** into the queue (Packages, Triangle button).
- After packing, checking, unpacking and "Remove originals" the window shows the result with number and size.

### Packing
- New button **Remove originals …** when packing (LZ4/zstd) was interrupted before the end and originals still lie next to the packs (game started, cancel, power loss). Every file is first compared byte for byte with the packs; if one differs, everything stays.

## Improvements
- **Dumping:** decrypted files no longer carry leftovers of deleted files in their unused gaps; the app writes zeros there. A PS4 game with its update in one folder now takes the version, pictures, trophy file and "What's new" from the update.
- **Dump list:** a dump folder of your own on the internal SSD is now searched too, so its dumps show up in "Dumps from the disc area" and can be deleted there.
- **Leftovers of ended games:** after a game that runs with Kraken Mount, a folder with a mount stayed until the next restart (`/mnt/sandbox/<title ID>_000` …). Other programs took the game for still running, and ShadowMountPlus refused to eject a drive for ten seconds after every game. The app now clears such leftovers a few seconds after the end, only when nothing of the title runs any more.
- **ShadowMountPlus and Kraken Mount together:** five minutes after each start Kraken Mount removed ShadowMountPlus games from the home screen if it had mounted those images itself before; a game started at that moment ended with "Device busy". The app now removes Kraken Mount's old entries beforehand.
- **Images with an interrupted change:** if writing the AMPR index, APR-EMU or PlayGo into a `.ffpkg` or `.ffpfs` was interrupted (crash, power loss), the app now resets the image before copying, moving, converting, starting, mounting, renaming and unpacking it, and checks all images itself after every start.
- **Start right after a change to an image:** ShadowMountPlus mounts an image only ten seconds after its last change; the app now waits out the rest instead of letting the console fail.
- **Start right after the end of a game:** if a game was closed with the PS button menu and started again in the app at once, the console was still releasing it (`0x80020010`); the app now asks twice more, three seconds apart.
- **Overheat protection:** "Off" and other limits apply at once, also during the countdown. While the guard holds the fan, the long-term history goes on.
- **Self-update:** if the new version does not report within three minutes, the app says so instead of showing "The app restarts." for good.
- **Disc auto backup:** if another job is running when a disc goes in, the app tries again by itself afterwards.
- **Web interface:** the question before deleting could lie hidden behind a window; when an answer of the console gets lost (Wi-Fi), downloads, payload profiles and pack jobs ask again instead of stopping; the folder picker and the permission checkboxes work with the keyboard and screen readers.
- **Fullscreen app:** "Start" waits 30 instead of 8 seconds for the answer, like the browser.
- **Texts:** about 160 missing translations per language added; 50 quoted button names now match the real buttons.

## Fixes
- **Console stays dark after "Restart":** if the app had been started or replaced many times since power-on, the console stayed dark when restarting and only came back after pressing the power button several times. Very likely cause: at every end the app gave back a reference to the root folder in the console's kernel that nobody had taken. It no longer does that; measured on the console, the count stays where it was after an app restart.
- **"Data removed due to corruption" after deleting saves:** "Delete" in the Saves tab and deleting saves in the file manager removed the files but left their entries in the console's save database. They now go as well (with a copy of the database before and a check after). Restoring adds missing entries back, from the backup the save came from.
- **Save backups:** the automatic backup and the "state before restoring" now contain a copy of the database. A database the console was writing to at that moment is no longer taken for a damaged one (the app used to put its old copy back and lost what the console had written).
- **File manager, same names:** if several selected entries had the same name (for example search hits from three folders), "Replace" put one over the other. Each further one now gets a number in its name.
- **Game profiles:** loading an empty or foreign file deleted all profiles and reported success. It is now refused, and the profiles stay.
- **Dumping PS4 games:** "Only update" removed a finished dump of the game, and the queue skipped the update because the game was already dumped.
- **Safe mode:** if the console accepts the restart and still runs after two minutes, the app takes the flag back; otherwise the next normal restart led into safe mode.
- **Overheat guard after rest mode:** it now starts anew after waking up instead of counting on with the values from before.
- **Full screen in the browser:** two rare gaps closed (the big window size could stay, and an emergency end of the app could take the console's menu with it).
- **Library:** after a restart, files from the backport folder counted as part of the game even when the folder was gone. A Kraken Mount PS4 fake install is recognised as a Kraken Mount game again.
- **Deleting a Kraken Mount PS4 package from the game list:** Kraken Mount deletes it itself now, as in the KrakenMount tab.
- **Handing over old PS4Mount games:** exactly the games named in the question are handed over.
- **Emulators:** the first catalogue loads in the background too; without internet the fullscreen app could stand still for up to a minute.
- **Spanish and Italian:** the target of a job is now "Destino" / "Destinazione" instead of the word for the target temperature.

## Notes
- **Updating:** "Update now" in the app is enough (from v2.8.0 on). Otherwise send the new ELF to port 9021 and copy the tiles FAKE86921 and FAKE86922 from this release again (the fullscreen app must be closed for that), then reload an open web page once.
- **Tried on the console (firmware 12.00, with test copies; the original of a PS4 game was only read):** a PS4 package with trophies built from a PS4 game and started through Kraken Mount without the trophy error; an image with zstd packs and AMPR EMU NG 0.5.4 built by Dump Forge 0.7.0 and started; a PS5 FPKG built with Dump Forge 0.7.0 and started, also with the queue held and released; the Square button and the full-screen button in the browser, also after rest mode and after restarting the console; the console restarted cleanly after many app starts; backing up saves, deleting saves in the file manager and restoring them with the database entries; dumping a PS4 disc with zeroed gaps.
- **Kraken Mount** stays at the official 0.5.1; the next version is tagged but not released yet.

## Downloads
| File | What it is for |
|---|---|
| `PS5_Cooling_System_Center_v2.15.0.elf` | The main program (send it to port 9021) |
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

**Full Changelog**: https://github.com/strongt1me/ps5-cooling-system-center-pro/compare/v2.14.0...v2.15.0
