# PS5 Cooling & System Center – Pro v2.17.4

## Highlights
- **Tested by a user on firmware 14.23 and 14.42:** the app, the fullscreen tile, the sensors and the web page start on both.

## Fixes
- **Log in one time zone:** the first lines of every start stood in UTC in `app.log`, the rest in local time, so an hour seemed to be missing. Now the whole log is in local time.
- **Clearer message after the start:** when the sender closes the connection after the start, which is normal, the log said "error 32: Broken pipe". Now it says that the connection is closed and that this is normal.

## Notes
- **Updating:** "Update now" in the app is enough (from v2.8.0 on). Otherwise send the new ELF to port 9021 and copy the tiles FAKE86921 and FAKE86922 from this release again (the fullscreen app must be closed for that), then reload an open web page once.
- **Tried on a PS5 Slim (firmware 12.00):** both fixes, in the log of the console.
- **Not tested on 14.23 and 14.42:** games, dumping, Kraken Mount and cooling under load. The two test runs were short.

## Downloads
| File | What it is for |
|---|---|
| `PS5_Cooling_System_Center_v2.17.4.elf` | The main program (send it to port 9021) |
| `FAKE86921.zip` | Fullscreen tile: copy the folder to `/data/homebrew/` |
| `FAKE86922.zip` | Browser tile: copy the folder to `/data/homebrew/` |
| `LIESMICH.txt` | Instructions (German) |
| `payload-manager.json` | List for itsPLK's Payload Manager: enter `https://github.com/strongt1me/ps5-cooling-system-center-pro/releases/latest/download/payload-manager.json` as the source, and it downloads the app from GitHub (with a SHA-256 check) |

## Thanks
To everyone whose work is in the app or makes it possible – the full list is in the app under "Credits" or Profile → Thanks. For this version especially [xXBneutzerNameXx](https://github.com/xXBneutzerNameXx) (PS5-Cleanup, da_Chris86 in the forum), who tested the app on firmware 14.23 and 14.42 and sent the logs that led to both fixes.

And to the testers who report bugs, send their logs and try test builds.

**Full Changelog**: https://github.com/strongt1me/ps5-cooling-system-center-pro/compare/v2.17.3...v2.17.4
