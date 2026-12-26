# PS5 Cooling & System Center – Pro v2.17.6

## Highlights
- **Incomplete PS4 packages are recognised before the installation**, with how much is missing.
- **Copying from an FTP server** no longer leaves out folders without a word.

## Fixes
- **Incomplete PS4 packages:** a PS4 game or update package that was still being copied, or whose copy was cut short, looked like a whole one to the app, and the installation only failed on the console. The app now compares the file size with what the package itself states, does not install an incomplete one, and says how much is missing. This also covers split packages and packages sent from the browser. PS5 packages and add-ons are not checked this way.
- **Copying folders from an FTP server:** when the server could not open a subfolder, the file manager took it for empty and reported the copy as done although its content was missing. The job now stops before copying and gives the reason. The message also appears when you open such a folder or ask for its size. Folders that really are empty work as before.
- **Fullscreen app, packing with LZ4 or zstd:** when a game had no AMPR index, the "Plan" line told you to build it first. Packing builds it by itself, and the line now says so.

## Notes
- **Updating:** "Update now" in the app is enough (from v2.8.0 on). Otherwise send the new ELF to port 9021 and copy the tiles FAKE86921 and FAKE86922 from this release again (the fullscreen app must be closed for that), then reload an open web page once.
- **Tried on a PS5 Slim (firmware 12.00):** a PS4 package cut short on purpose, copied to the console and sent from a PC, was refused, and complete ones were not. A folder that a public FTP server does not open was reported, and normal and empty folders were copied as before.

## Downloads
| File | What it is for |
|---|---|
| `PS5_Cooling_System_Center_v2.17.6.elf` | The main program (send it to port 9021) |
| `FAKE86921.zip` | Fullscreen tile: copy the folder to `/data/homebrew/` |
| `FAKE86922.zip` | Browser tile: copy the folder to `/data/homebrew/` |
| `LIESMICH.txt` | Instructions (German) |
| `payload-manager.json` | List for itsPLK's Payload Manager: enter `https://github.com/strongt1me/ps5-cooling-system-center-pro/releases/latest/download/payload-manager.json` as the source, and it downloads the app from GitHub (with a SHA-256 check) |

## Thanks
To everyone whose work is in the app or makes it possible – the full list is in the app under "Credits" or Profile → Thanks. For this version especially [phantomptr](https://github.com/phantomptr): PS5Upload 14.0.7 gave the idea for both checks.

And to the testers who report bugs, send their logs and try test builds.

**Full Changelog**: https://github.com/strongt1me/ps5-cooling-system-center-pro/compare/v2.17.5...v2.17.6
