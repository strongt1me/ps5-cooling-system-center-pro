# PS5 Cooling & System Center – Pro v2.17.0

## Highlights
- **Prepared for newer firmware:** the app, its tiles and its Dump Forge now know every firmware from 1.00 to 14.40. Only 12.00 has been tried so far.
- **New versions of Kraken Mount (0.6.2) and Dump Forge (0.7.2).**
- **Stopping payloads also works for programs that rename themselves**, and the app says so honestly when one hangs.

## New
### Firmware
- **Firmware 14.23 and 14.40:** the app and the tiles are built with the PS5 payload SDK v0.52. A program only starts on a firmware that the start code of its SDK knows.
- **Dump Forge from firmware 14.00 on:** the built-in Dump Forge was still built with an older SDK whose start code ends at 13.60. It could therefore not start on newer firmware, and neither could any job that needs it. It is now built with v0.52 as well.

### Payloads
- **Payloads that rename themselves are in the list** and can be stopped. Until now the page only showed programs whose name ends in `.elf`. System programs and games stay out.

### Third-party components
- **Kraken Mount 0.6.2** starts on every firmware up to 14.42. Its own page names the running game when starting is blocked and has a "Rescan" button in the empty library; "Stop" is now under "Settings" → "Maintenance".
- **Dump Forge 0.7.2** (the app's own build with the trophy entries in the PS4 package). Its own page now has "Edit and retry" in the queue, and it works in a PS4 update that is there as a folder.
- **ShadowMountPlus 1.7beta13b** was read through: it now sets missing execute permissions in game folders on the internal SSD and the M.2 SSD by itself. The manual says so too.

## Improvements
- **Saves in the browser:** "Refresh" and, to its left, "Back to overview" are now in the row of the tabs instead of a row of their own below it.

## Fixes
- **Hanging payload:** when the console holds on to a crashed program, the app still reported it as stopped. It now says that only a restart of the console ends it.
- **Payload list, version numbers:** a letter behind a pre-release now counts as newer (1.7beta13b after 1.7beta13); until now this update would not have been offered. ShadowMountPlus 1.7beta13b carries the tag "1.17beta13b" on GitHub by mistake; the app reads it correctly.

## Notes
- **Updating:** "Update now" in the app is enough (from v2.8.0 on). Otherwise send the new ELF to port 9021 and copy the tiles FAKE86921 and FAKE86922 from this release again (the fullscreen app must be closed for that), then reload an open web page once.
- **Tried on a PS5 Slim (firmware 12.00):** both tiles, the new button row of the saves page, stopping a payload that renamed itself, Kraken Mount 0.6.2 with started games, and packages built with Dump Forge 0.7.2: a PS5 package and PS4 packages at the levels "Balanced" and "Smallest" (5.0 GB became about 1.63 GB each; both started through Kraken Mount without a trophy error).
- **Not tried:** any firmware from 14.00 on – if you have such a console, a short report helps a lot. The message for a hanging payload and the version numbers of the payload list were only checked on the PC, ShadowMountPlus 1.7beta13b was only read.

## Downloads
| File | What it is for |
|---|---|
| `PS5_Cooling_System_Center_v2.17.0.elf` | The main program (send it to port 9021) |
| `FAKE86921.zip` | Fullscreen tile: copy the folder to `/data/homebrew/` |
| `FAKE86922.zip` | Browser tile: copy the folder to `/data/homebrew/` |
| `LIESMICH.txt` | Instructions (German) |
| `payload-manager.json` | List for itsPLK's Payload Manager: enter `https://github.com/strongt1me/ps5-cooling-system-center-pro/releases/latest/download/payload-manager.json` as the source, and it downloads the app from GitHub (with a SHA-256 check) |

## Thanks
To everyone whose work is in the app or makes it possible – the full list is in the app under "Credits" or Profile → Thanks. For this version especially:
- **EchoStretch** for the PS5 payload SDK v0.52, and **John Törnblom** and the contributors of the PS5 payload SDK it is based on,
- **quer3q** for Kraken Mount, Dump Forge and AMPR EMU NG,
- **drakmor** for ShadowMountPlus,
- **itsPLK** for the Payload Manager.

And to the testers who report bugs, send their logs and try test builds.

**Full Changelog**: https://github.com/strongt1me/ps5-cooling-system-center-pro/compare/v2.16.0...v2.17.0
