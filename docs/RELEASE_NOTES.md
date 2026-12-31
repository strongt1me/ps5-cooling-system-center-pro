# PS5 Cooling & System Center – Pro v2.17.8

## Highlights
- **The user ID next to each user of the saves:** it is the name of the user's folder on the console, so you know the path when you back up by hand. Suggested by peppi01.
- **Kraken Mount 0.6.5** is built in: it no longer writes to the drive while the console goes to rest, which could crash it.
- **The whole program was reviewed:** many corrections in converting, dumping, the file manager, payloads, updates and saves.

## New
- **User ID:** under "Saves", "Back up now", "Restore" and "Other console" show the user ID of each user, also where you choose the user for a ZIP file, in the browser and in the fullscreen app. In the browser, "Restore" and "Other console" now also show the user's picture. The saves are in `/user/home/<user ID>`; the manual explains the path in all seven languages.
- **Saves put in from another console:** a few games use the save of another title. The app now reads the game's own title ID from the save and enters it in the console's save database.
- **Backups before a restore** have a list of their own with up to 100 entries and no longer push out the ones you made by hand. The fullscreen app shows all of them.
- **Kraken Mount:** a scan or a cache build that rest mode interrupted runs again after waking up.

## Changes
- **Closing the text editor in the browser** with unsaved changes asks first.
- **Payloads you replaced by hand:** the app asks before an update overwrites them.
- **Updating the app** now also waits for the convert queue and the package queue.
- **Night mode** follows the time zone of the console, including daylight saving time.

## Fixes
- **Profile picture:** a picture set with the app could show the tick of an officially verified profile next to the name. To remove it, set the picture once more and restart the PS5.
- **Dumping:** a half-deleted old dump could appear as a finished one after the app was closed at the wrong moment, and the message after stopping said the old dump stays although it was already deleted.
- **Original after converting or moving:** the original is deleted only when the result is safely on the drive, even if the power fails at that moment.
- **Packing (LZ4 and zstd):** leftovers of a cancelled run no longer count as used space.
- **Deleting a game or a backup:** if it breaks off, no half game is left that still looks like a whole one.
- **File manager:** moving and replacing between two paths to the same folder (for example `/data` and `/user/data`) could lose both files; the app now recognises them as the same file. Saved passwords of network connections are no longer handed out.
- **FTP and WebDAV servers:** entries the app cannot read are counted and named instead of missing silently.
- **Payload profiles** follow the new file name after a payload update; before, they reported "not started".
- **Wrong date on the console:** if a secure connection fails because of it, the app now says so.
- **After rest mode** the log no longer shows impossible CPU values.

## Notes
- **Updating:** "Update now" in the app is enough (from v2.8.0 on). Otherwise send the new ELF to port 9021 and copy the tiles FAKE86921 and FAKE86922 from this release again (the fullscreen app must be closed for that), then reload an open web page once. If Kraken Mount is running, switch it off and on again once so that the new version starts.
- **Tried on a PS5 Slim (firmware 12.00):** the app and Kraken Mount 0.6.5 run there, also after rest mode, and the fullscreen app was looked through.
- **Not tried on a console yet:** putting in a save that belongs to another title (tested on the PC only, there was no such save), and how the user ID and the removed tick look on the TV.

## Downloads
| File | What it is for |
|---|---|
| `PS5_Cooling_System_Center_v2.17.8.elf` | The main program (send it to port 9021) |
| `FAKE86921.zip` | Fullscreen tile: copy the folder to `/data/homebrew/` |
| `FAKE86922.zip` | Browser tile: copy the folder to `/data/homebrew/` |
| `LIESMICH.txt` | Instructions (German) |
| `payload-manager.json` | List for itsPLK's Payload Manager: enter `https://github.com/strongt1me/ps5-cooling-system-center-pro/releases/latest/download/payload-manager.json` as the source, and it downloads the app from GitHub (with a SHA-256 check) |

## Thanks
To everyone whose work is in the app or makes it possible – the full list is in the app under "Credits" or Profile → Thanks. For this version especially peppi01 for the idea with the user ID, [quer3q](https://github.com/quer3q) for Kraken Mount, [earthonion](https://github.com/earthonion) for Garlic SaveMgr and [phantomptr](https://github.com/phantomptr) for ps5upload, whose change logs led to two of the corrections.

And to the testers who report bugs, send their logs and try test builds.

**Full Changelog**: https://github.com/strongt1me/ps5-cooling-system-center-pro/compare/v2.17.7...v2.17.8
