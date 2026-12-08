# PS5 Cooling & System Center – Pro v2.8.0

## Highlights
- **Updates from within the app:** Once a day the app asks GitHub for a new version and shows a note – in the browser and in the fullscreen app. "Update now" downloads the app and only the tiles that are already on the console, checks every file and starts the new version. Nothing is installed without a click.
- **Console browser:** The Circle button now steps back (closes windows, goes up a folder in the file manager). The browser only closes on a long press.
- **Fullscreen app catches up with the browser:** temperature history, per-game dump settings on the Disc tab, more settings.
- **Nothing about ejecting a drive has changed.**

## New
### Update from within the app (browser and fullscreen app)
- Option **Check for new versions** (on by default; browser: below the operating mode, fullscreen app: Cooling → Settings → Update). **Search now** asks at once.
- If there is a newer release, the browser shows a note with **What's new?**, **Update now** and **Later** (quiet for a day). The fullscreen app asks once with a window that names the files and their size.
- **Update now** loads the app ELF and only the tiles that are already installed (fullscreen only, browser only or both). Every file is checked against the SHA-256 checksum from GitHub; too little space or a wrong file stops it without replacing anything.
- The tiles are replaced first (the fullscreen tile only once it is closed), then the new ELF is sent to the loader on port 9021. The loader itself is never replaced.
- While a job is running (copying, packing, backing up …) the update does not start; if a job starts during the download, the app waits for it (up to 30 minutes).
- **Important:** This is the first version with this feature. Install v2.8.0 by hand once; from then on the app can update itself.

### Console browser: Circle button
- Closes what was opened last (window, info box, menu, expanded sections, search), in the file manager it goes up one folder at a time.
- When nothing is open any more, "Close the browser?" appears; holding the Circle button closes the browser from anywhere.
- Only in the console browser; phone and PC are unchanged.

### Fullscreen app
- **Cooling → History:** the long-term temperature history like the browser card (up to 24 hours, highest values, gaps where the console was asleep or off).
- **Disc tab:** every game in the dump queue has its own settings (decrypt, FSELF, backport, PS4 game/update split).
- **Settings:** "Display via mic button", "Reapply fan value" and "Keep cooling performance" (expert).
- Payload queue "Remove all", deleting saved store payloads, smaller steps for the over-temperature slider.

## Improvements
- **Lowering "Keep per game"** (automatic backups): both interfaces say beforehand how many older backups will go.
- **Name template for converting:** `{title}` and `{source}` work as well as `{titel}` and `{quelle}`.
- **Browser:** larger click areas (close buttons, check boxes, fan sliders, compact game cards), payload rows always show size and date, compact cards on narrow phones fit in one row again.
- **Payload Manager 0.6.6:** if the console's name lookup fails, the app also asks the DNS servers set on the console.
- **Fonts of the fullscreen app** baked with stb_truetype 1.28 (full kerning).
- Many display fixes in seven languages in the browser and the fullscreen app.

## Bug fixes
- **Images edited directly (AMPR EMU/index in `.ffpkg`/`.ffpfs`):** an interrupted write is always rolled back, a half-written image is never mounted again, unreadable journals are kept instead of renamed; two crashes with broken images found by fuzzing are fixed.
- **Automatic backup:** "Keep per game" only removes backups of this console and the same users (before, backups of another console on the same drive could go); a game started during a backup no longer drops it.
- **Disc tab:** deleting a dump checks that it is still the same dump (another stick with the same folder name is not touched).
- **Dump to USB:** the space check counts whole clusters of the target, so a dump no longer fails shortly before the end.
- **Power options:** "Rest mode" only takes the system interface path when rest mode is surely turned on.
- **Night mode** saved in the fullscreen app now keeps the console's time zone.
- Splitting a package, zstd/LZ4 packing and ShadowMountPlus with many titles (up to 4096) are more robust.

## Notes
- **Eject:** Ejecting and the eject buttons are unchanged.
- **Tried on the Slim (firmware 12.00):** the update from 2.6.9 to 2.7.0 with both tiles; cancel during the download; refusal while a job runs; waiting for a job that started during the download; the fullscreen app open (its tile was replaced after it was closed). Dump Forge 0.6.2 built an FPKG (verified). Circle button in the console browser, automatic backup and AMPR EMU NG directly in an `.ffpkg`.
- **On the PC:** 60 host tests and 436 tests of the fullscreen app are green; two fuzzers for reading and editing images.
- Send the new ELF to port 9021 and copy the tiles FAKE86921 and FAKE86922 from this release again (the fullscreen app must be closed for that). After that, reload an open web page once.

## Downloads
| File | What it is for |
|---|---|
| `PS5_Cooling_System_Center_v2.8.0.elf` | The main program (send it to port 9021) |
| `FAKE86921.zip` | Fullscreen tile: copy the folder to `/data/homebrew/` |
| `FAKE86922.zip` | Browser tile: copy the folder to `/data/homebrew/` |
| `LIESMICH.txt` | Instructions (German) |
| `payload-manager.json` | List for itsPLK's Payload Manager: enter `https://github.com/strongt1me/ps5-cooling-system-center-pro/releases/latest/download/payload-manager.json` as the source, and it downloads the app from GitHub (with a SHA-256 check) |

## Thanks
To everyone whose work is in the app or makes it possible – the full list is in the app under "Credits" or Profile → Thanks. Especially:
- **drakmor** for ShadowMountPlus, through which the app ejects USB drives,
- **quer3q** for Kraken Mount, Dump Forge and AMPR EMU NG,
- **itsPLK** for the Payload Manager,
- **BlackBearReloaded** for ps5-homebrew-ui, on which the fullscreen app is built,
- **PSBrew** for MkPFS,
- **abcde6543** for PS5-NTFS-BROWSER,
- **gasb07** for PS4Mount,
- **John Törnblom** and the contributors of the PS5 payload SDK.

And to the testers who report bugs, send their logs and try test builds.

**Full Changelog**: https://github.com/strongt1me/ps5-cooling-system-center-pro/compare/v2.7.0...v2.8.0
