# PS5 Cooling & System Center – Pro v2.17.1

## Highlights
- **APR-EMU and PlayGo files work again for game folders that have a backport folder.** The app refused to change them until now.
- **Works with ShadowMountPlus 1.7beta14a**, which has a new rule for backport folders.

## Improvements
- **ShadowMountPlus 1.7beta14a:** from 1.7beta14 on, the `fakelib` in the backport folder and the `fakelib` of the game count together; if both hold a file of the same name, the one in the backport folder wins. Before, only the backport folder counted. The marks and details in the game list, the window "AMPR & APR-EMU" (browser and fullscreen app) and the check of packed games follow the version that is running.
- **Update search when GitHub slows down:** GitHub accepts at most 60 requests per hour from one internet connection, all devices together. The app then only showed "http_status 403". It now says that GitHub is limiting the requests and that you should try again later. The same goes for loading new versions of Kraken Mount and Dump Forge.

## Fixes
- **Game folder with a backport folder:** when a backport folder with a `fakelib` lay beside a game folder, the APR-EMU or PlayGo file could not be changed. It now goes into the backport folder, as the manual says.
- **AMPR index for game folders with a backport folder:** the index did not list the files of the backport folder. If a game file lay only there, the game quit right after its start. These files are now in the index, and they stay unpacked when packing into LZ4 or zstd packs. If you have such a game folder: rebuild the AMPR index once.
- **Games packed with LZ4 that quit right at their start:** when packing with LZ4, the app now installs AMPR EMU NG instead of `0.4.2.1 test-pack`. With the older file a test game did not start once packed, with AMPR EMU NG it ran from the same packs. If the game already holds a file that reads packs, it stays; in a backport folder it was always replaced until now.
- **Mark "Backport" in the game list:** its hint stayed German in the other languages when the files came from a backport folder.

## Notes
- **Updating:** "Update now" in the app is enough (from v2.8.0 on). Otherwise send the new ELF to port 9021 and copy the tiles FAKE86921 and FAKE86922 from this release again (the fullscreen app must be closed for that), then reload an open web page once.
- **Tried on a PS5 Slim (firmware 12.00, ShadowMountPlus 1.7beta12):** installing and removing an APR-EMU file for a PS5 game folder with a backport folder, and starting that game. The AMPR index: with a game file that lies only in the backport folder, the game quit right after its start with the old index and ran again with the new one. Packing with LZ4 (with and without a backport folder) and with zstd, then starting from the packs with AMPR EMU NG. Several saves in one job: two games backed up, restored and exported together. The file manager with a real FTP server (the console's own): reading folders and files, copying to the console, writing is refused.
- **A game you already packed with LZ4 quits right at its start?** Install AMPR EMU NG under "APR-EMU in the game"; the packs can stay.
- **Not tried on a console:** the new rule of ShadowMountPlus from 1.7beta14 on and the message about GitHub's limit (both only checked on the PC), and any firmware from 14.00 on – if you have such a console, a short report helps a lot.

## Downloads
| File | What it is for |
|---|---|
| `PS5_Cooling_System_Center_v2.17.1.elf` | The main program (send it to port 9021) |
| `FAKE86921.zip` | Fullscreen tile: copy the folder to `/data/homebrew/` |
| `FAKE86922.zip` | Browser tile: copy the folder to `/data/homebrew/` |
| `LIESMICH.txt` | Instructions (German) |
| `payload-manager.json` | List for itsPLK's Payload Manager: enter `https://github.com/strongt1me/ps5-cooling-system-center-pro/releases/latest/download/payload-manager.json` as the source, and it downloads the app from GitHub (with a SHA-256 check) |

## Thanks
To everyone whose work is in the app or makes it possible – the full list is in the app under "Credits" or Profile → Thanks. For this version especially **drakmor** for ShadowMountPlus.

And to the testers who report bugs, send their logs and try test builds.

**Full Changelog**: https://github.com/strongt1me/ps5-cooling-system-center-pro/compare/v2.17.0...v2.17.1
