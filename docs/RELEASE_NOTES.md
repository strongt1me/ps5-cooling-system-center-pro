# PS5 Cooling & System Center – Pro v2.17.9

## Highlights
- **Dump Forge 0.7.4** is built in: PS4 packages keep everything the game needs to start.
- **DLC with only a licence key** become packages the console installs.
- **Installed DLC are recognised at once:** installing a DLC no longer waits a minute and a half at the end.

## Changes
- **Dump Forge 0.7.4:** it writes the trophies of a PS4 package itself now, so the app no longer needs its own build for that.
- **Installing a DLC that is already there:** the app says so before it starts. It overwrites nothing; to reinstall, delete the DLC on the console first.
- **Error 0x80B2116C while installing a DLC** has an explanation of its own.
- **DLC whose data are missing from the game folder:** the hint about it appears in the language of the app.

## Fixes
- **PS4 packages:** they kept only one of the game's PlayGo chunks, and some games stopped at 99 %. Build the package for such a game again.
- **DLC with only a licence key:** their packages had an empty image, and a game could crash on it. Build these packages again. If you already installed the old ones, delete them on the console first.
- **DLC installation:** every one ended after about 90 seconds with a note that the DLC is not in the console's list yet, although it was there.

## Notes
- **Updating:** "Update now" in the app is enough (from v2.8.0 on). Otherwise send the new ELF to port 9021 and copy the tiles FAKE86921 and FAKE86922 from this release again (the fullscreen app must be closed for that), then reload an open web page once.
- **Tried on a PS5 Slim (firmware 12.00):** a PS4 game with 88 PlayGo chunks keeps them all, installs and starts; a PS5 game was built as a package with five kinds of DLC, all of them installed, and the game starts with them.
- **Not tried yet:** whether a game unlocks the content of a DLC that has only a licence key (the DLC of the test were made up), and a PS4 game that stopped at 99 % before.

## Downloads
| File | What it is for |
|---|---|
| `PS5_Cooling_System_Center_v2.17.9.elf` | The main program (send it to port 9021) |
| `FAKE86921.zip` | Fullscreen tile: copy the folder to `/data/homebrew/` |
| `FAKE86922.zip` | Browser tile: copy the folder to `/data/homebrew/` |
| `LIESMICH.txt` | Instructions (German) |
| `payload-manager.json` | List for itsPLK's Payload Manager: enter `https://github.com/strongt1me/ps5-cooling-system-center-pro/releases/latest/download/payload-manager.json` as the source, and it downloads the app from GitHub (with a SHA-256 check) |

## Thanks
To everyone whose work is in the app or makes it possible – the full list is in the app under "Credits" or Profile → Thanks. For this version especially [quer3q](https://github.com/quer3q) for Dump Forge.

And to the testers who report bugs, send their logs and try test builds.

**Full Changelog**: https://github.com/strongt1me/ps5-cooling-system-center-pro/compare/v2.17.8...v2.17.9
