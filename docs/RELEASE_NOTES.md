# PS5 Cooling & System Center – Pro v2.17.7

## Highlights
- **Dump Forge 0.7.3 and Kraken Mount 0.6.4** are built in, and the app now uses only these built-in versions.
- **The convert job shows what Dump Forge has to say** about the result, in the browser and in the fullscreen app.
- **The exFAT image is now the recommended format** when you convert a game folder.

## New
- **Notes from Dump Forge:** when a package or a packed image turns out differently from what you would expect, although the job goes on and ends well, the job now says so. Examples are a PlayGo layout that could not be kept or an image in the wrong format. In the fullscreen app, the "Convert" card under Jobs shows how many notes there are, and the Square button opens them once the job has ended. The queue and the log have them too.
- **PS5 packages keep the game's own PlayGo layout** (chunks, scenarios, languages) when its files are intact. For some games this fixes a black screen or locked menu entries; build the package again for that.
- **"This is the whole game":** a PS4 game that was dumped with its update installed calls itself an update, and "PS4 PKG (with trophies)" was greyed out. For such a source there is now this switch, and with it the package can be built. An update on its own still does not make a playable package.
- **Kraken Mount recognises PS4 games whose title ID does not start with CUSA**, and an installer call of the console that never returns no longer blocks it until a restart.

## Changes
- **No more downloading Dump Forge or Kraken Mount from GitHub in the app.** New versions are checked by us and come with an update of the app. Files you put into the old folders stay there but are no longer used. Looking for a new version of the app and loading a newer AMPR EMU NG work as before.
- **Recommended format:** the exFAT image is first in the list and preselected, because the console plays from it without unpacking anything. ffpfsc saves space but is unpacked while you play.

## Fixes
- **Building a PS5 package:** the progress bar often showed 100 % while a quarter of the game was still to come, and the time left was missing. Size, percentage and time left are now right from start to end.
- **Kraken Mount and rest mode:** when the console goes to rest, Kraken Mount closes its page for a moment. The app took that for "switched off". It now shows that Kraken Mount is resting and does not start a second copy.
- **Dump Forge that does not answer:** the app no longer starts a job with it. The convert queue tries again up to ten times instead of giving the entry up at once.
- **Save data ZIP files and Garlic SaveMgr 2.0.12:** Garlic SaveMgr refused ZIP files of saves with very many files, and saves from its newer ZIP files were given permissions that were too narrow. Both work now.

## Notes
- **Updating:** "Update now" in the app is enough (from v2.8.0 on). Otherwise send the new ELF to port 9021 and copy the tiles FAKE86921 and FAKE86922 from this release again (the fullscreen app must be closed for that), then reload an open web page once.
- **Tried on a PS5 Slim (firmware 12.00) with real games:** PS5 packages were built and started with Kraken Mount, the notes from Dump Forge and the progress bar were checked during a build, a PS4 package with trophies was built, PS5 and PS4 saves were restored from ZIP files, and after rest mode Kraken Mount had all games ready again.
- **Not tried on a console yet:** a package that keeps a game's own PlayGo layout, and the package of a PS4 game dumped with its update.

## Downloads
| File | What it is for |
|---|---|
| `PS5_Cooling_System_Center_v2.17.7.elf` | The main program (send it to port 9021) |
| `FAKE86921.zip` | Fullscreen tile: copy the folder to `/data/homebrew/` |
| `FAKE86922.zip` | Browser tile: copy the folder to `/data/homebrew/` |
| `LIESMICH.txt` | Instructions (German) |
| `payload-manager.json` | List for itsPLK's Payload Manager: enter `https://github.com/strongt1me/ps5-cooling-system-center-pro/releases/latest/download/payload-manager.json` as the source, and it downloads the app from GitHub (with a SHA-256 check) |

## Thanks
To everyone whose work is in the app or makes it possible – the full list is in the app under "Credits" or Profile → Thanks. For this version especially [quer3q](https://github.com/quer3q) for Dump Forge and Kraken Mount, and [earthonion](https://github.com/earthonion) for Garlic SaveMgr.

And to the testers who report bugs, send their logs and try test builds.

**Full Changelog**: https://github.com/strongt1me/ps5-cooling-system-center-pro/compare/v2.17.6...v2.17.7
