# PS5 Cooling & System Center – Pro v2.16.0

## Highlights
- **A much bigger file manager:** bookmarks, typed paths, picture zoom, downloading a selection, the largest files, starting payloads and installing packages from any folder, ZIP and 7z, and network shares (SMB, FTP, WebDAV).
- **A simpler saves page:** four tiles – back up now, restore, automatic backup, other console – and the newest backups with all their games.
- **The D-pad goes where you point it**, in the console's browser and in the fullscreen app.
- **Very large packages install:** the app waits as long as the console still reads, and shows how far it is.
- **PS4 packages get smaller and safer:** four levels as for the FPKG, and a package that could power the console off is no longer installed.

## New
### File manager
- **Bookmarks** next to the places, **type a path**, **new text file**, and pictures you can **zoom, move and rotate** (also in the fullscreen app, PNG and JPEG).
- **Download several entries** at once as one TAR file or one by one (browser on a phone or PC); in the fullscreen app a QR code opens the same selection on your phone.
- **Results** of the last copy, move and delete jobs, and the **50 largest files and folders** of a drive or folder.
- **Open files directly:** start a `.elf` as a payload or add it to the payloads, see the info of a `.pkg` and install it, open an `.img` as an NTFS image.
- **ZIP and 7z:** look inside and unpack, also split archives and on NTFS drives, as a job with progress and cancel.
- **Network:** SMB shares of a PC or NAS (SMB 2 and 3), FTP servers and WebDAV servers, read-only: browse, search, download and copy to the console.
- "Whole system" is now called **"System area"** and no longer shows a misleading free space.

### Saves
- **Four tiles** to start with, each opening only its part; "Back to overview" (fullscreen app: Circle) goes back.
- **Last backed up:** the three newest backups with all their games.
- **Every backup shows all its games.**
- **Checkboxes for restoring and reading out**, as for backing up: tick the games of a backup and restore them with one button, or tick the titles to read out for another console. Several games run one after the other in one job ("Game 2 of 3"); each still gets its own backup of the state before. In the fullscreen app the X button ticks.
- **"As ZIP" is now "Read out for another console"** (fullscreen app: "Read out to …") and says that this is not a backup for this console.
- The file manager shows the **game's name** for folders of games that are no longer installed.

### App update
- **Older copies in the autoloader and in the Payload Manager** can be replaced along with the update, so the next jailbreak does not start the old version again. Each copy is shown with a box you can untick.

### PS4 packages
- **Four levels for "PS4-PKG (with trophies)":** Fast (recommended), Balanced, Smallest and Uncompressed. Until now these packages were always uncompressed. The target still needs room for the whole game, so FAT32 only works up to 4 GB.
- **Protection against packages that can power the console off:** a PS4 game or update whose `param.sfo` is missing or has malformed ids is no longer installed by the app, which names the field. When it builds an image from a PS4 folder, it blanks the affected field in the image; the folder stays as it is.
- **A finished PS4 package is read back:** if its `param.sfo` is not in order, the package is removed again and the message names the field. A game folder whose id or version field has an unusual form is refused before the build, with the field's name; it can still be converted to an image.
- **Not enough room while installing** (`0x80B21104`) is now explained in plain words. The hint before the install counts as the console does: the package size, a fifth of it and 2 GB.

### Third-party components
- **Dump Forge 0.7.1** (the app's own build with the trophy entries in the PS4 package), **Kraken Mount 0.6.1** and AMPR EMU NG 0.5.4. ShadowMountPlus 1.7beta13 was read through; nothing in the app had to change for it.
- **Kraken Mount 0.6.1:** a homebrew app that was already running when it started no longer powers the console off when it is closed (CE-108262-9). The fix comes from this project. Images from tools based on MkPFS are read.

## Improvements
- **D-pad in the console's browser:** from an empty spot it goes to the next target in that direction; windows and menus keep the pointer inside once the first press brought it in; up and down go row by row; sliders change with left and right.
- **D-pad in the fullscreen app:** long menus scroll, menus start on a usable line, lists keep their line while entries come and go.
- **Messages in the browser** that are done go away by themselves after 5 seconds; errors and warnings stay.
- **Backups tab without backups** now says where saved game saves are.
- **New save backups go to `PS5-Sicherung/Spielstände`**; backups in the old folder stay in the list and are moved over after the first restore.

## Fixes
- **A 212 GB package failed** with "not accepted within 120 seconds" although the console was still reading its index. The app now waits as long as the console reads, and the progress bar shows the index reading instead of "0 %".
- **PS5 browser:** buttons that choose or save a file (upload, load and back up profiles, exports) are gone there. The console's browser cannot do that and reported CE-116960-3.
- **Restoring saves:** the wrong warning "have no entry in the console's list" for many PS5 games is fixed.
- **Queue in the fullscreen app:** a message longer than its line (an error with a path) is now written out in full below the list.
- **Dumping on firmware 14.00 to 14.23:** the decrypt step was missing there and is available now (by ZigZagBoi1). Not tried on a console with 14.xx yet.
- **Many smaller fixes** from a review of the whole program (saves, file manager, network, archives, translations); the full list is in the CHANGELOG.

## Notes
- **Updating:** "Update now" in the app is enough (from v2.8.0 on). Otherwise send the new ELF to port 9021 and copy the tiles FAKE86921 and FAKE86922 from this release again (the fullscreen app must be closed for that), then reload an open web page once.
- **Network shares** are read-only. FTP and WebDAV over `http://` send passwords and files unencrypted; a password is stored only if you ask for it.
- **Tried on a PS5 Slim (firmware 12.00):** every file manager stage, the package install, the D-pad in the browser, the saves page with the controller in both interfaces, Kraken Mount 0.6.1 with a started game, an FPKG and an image with zstd packs built with Dump Forge 0.7.1, and a PS4 package at the level "Fast" (5.0 GB became 1.76 GB; it started through Kraken Mount without a trophy error). Not tried: the PS4 levels "Balanced" and "Smallest" on the console (checked on the PC), SMB on Samba or a NAS, FTP servers on a NAS or PC, restoring or reading out several games at once on the console (tested on the PC).

## Downloads
| File | What it is for |
|---|---|
| `PS5_Cooling_System_Center_v2.16.0.elf` | The main program (send it to port 9021) |
| `FAKE86921.zip` | Fullscreen tile: copy the folder to `/data/homebrew/` |
| `FAKE86922.zip` | Browser tile: copy the folder to `/data/homebrew/` |
| `LIESMICH.txt` | Instructions (German) |
| `payload-manager.json` | List for itsPLK's Payload Manager: enter `https://github.com/strongt1me/ps5-cooling-system-center-pro/releases/latest/download/payload-manager.json` as the source, and it downloads the app from GitHub (with a SHA-256 check) |

## Thanks
To everyone whose work is in the app or makes it possible – the full list is in the app under "Credits" or Profile → Thanks. Especially:
- **ItsBlurf** for BFpilot, the model for the new file manager features and for the browser over the whole TV, and **owendswang** for the idea,
- **quer3q** for Kraken Mount, AMPR EMU NG and Dump Forge,
- **ZigZagBoi1** for the contribution that brings decrypting a dump to firmware 14.00 to 14.23,
- **Ronnie Sahlberg** for libsmb2 and **Igor Pavlov** for the LZMA SDK,
- **drakmor** for ShadowMountPlus,
- **BlackBearReloaded** for the ProsperoStore and ps5-homebrew-ui, on which the fullscreen app is built,
- **itsPLK** for the Payload Manager,
- **PSBrew** for MkPFS,
- **abcde6543** for PS5-NTFS-BROWSER,
- **John Törnblom** and the contributors of the PS5 payload SDK.

And to the testers who report bugs, send their logs and try test builds.

**Full Changelog**: https://github.com/strongt1me/ps5-cooling-system-center-pro/compare/v2.15.2...v2.16.0
