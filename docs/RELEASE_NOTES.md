# PS5 Cooling & System Center – Pro v2.7.0

## Highlights
- **Automatic backup of saved data:** If you switch it on, the app backs up a game's saved data by itself as soon as the game ends – but only if the data has changed.
- **Keep only the newest:** "Keep per game" (0 to 100, 10 by default) removes older automatic backups of a game by itself. Backups made by hand always stay.
- **ProsperoEden saved data:** If the emulator ProsperoEden is on the console, its saved data can be backed up, verified and restored like the rest.
- **Nothing about ejecting a drive has changed.**

## New
### Automatic backup (saved data)
- Browser: card "Automatic backup". Fullscreen app: line "Back up when a game ends" above the backups (the X button switches it, the square button opens target and "Per game"). Off by default.
- When a game starts, the app notes the state of its saved data (name, size and time of every file; nothing is read). 20 seconds after the game ends it compares again and backs up only the users whose saved data changed.
- It is the same backup as one made by hand: read back and verified with SHA-256, marked "automatic" in the list, folder `<time>_auto_<title ID>`.
- Target: one of the drives in the list, the internal SSD included. If it is missing when the game ends, the history and the card say so.
- If another job is running, the app tries again every 30 seconds (for ten minutes at most, up to eight games can wait). If the app is restarted during that time (for example by a new ELF), it makes the backup afterwards.
- Apps such as YouTube are not watched.

### ProsperoEden saved data
- Shows up as its own entry "ProsperoEden" in the group "ProsperoEden games" as soon as the emulator is on the console (as `PPSA99008` or `PPSA99016`).
- Backing up, verifying, restoring (with a backup of the state before) and automatic backup work as for the other games.
- They are plain files: deleting, "As ZIP" and importing are not offered for them; use the file manager for that.

## Improvements
- The list shows the newest 100 backups (40 before). The app reads the file list of each backup only once, so the page loads quickly even with many backups.

## Bug fixes
- **Translations:** 224 texts per language (messages about the AMPR index, APR-EMU and "straight into the image") from v2.6.0 were in the wrong place in the dictionary and stayed German. They are translated now.
- A missing internal target is called "Internal SSD" in the drop-down, as everywhere else.

## Notes
- **Eject:** Ejecting and the eject buttons are unchanged.
- **Tried on the Slim (firmware 12.00):** automatic backup with a PS5 game: without a change "not changed", after the end the backup (verified), "Keep per game" 1 removes the older one, other backups stay.
- **Tried on the Pro:** ProsperoEden detected, backed up by hand and automatically, verified and restored – also into a missing game folder. New folders get the same permissions and owner as the emulator's own, the files are byte-identical. Whether the emulator saves into them during a game has not been tried.
- **On the PC:** new test `test/saveauto` with 108 checks (also runs on GitHub); the other saved-data tests are still green.
- Send the new ELF to port 9021 and copy the tiles FAKE86921 and FAKE86922 from this release again (the fullscreen app must be closed for that). After that, reload an open web page once.

## Downloads
| File | What it is for |
|---|---|
| `PS5_Cooling_System_Center_v2.7.0.elf` | The main program (send it to port 9021) |
| `FAKE86921.zip` | Fullscreen tile: copy the folder to `/data/homebrew/` |
| `FAKE86922.zip` | Browser tile: copy the folder to `/data/homebrew/` |
| `LIESMICH.txt` | Instructions (German) |
| `payload-manager.json` | List for itsPLK's Payload Manager: enter `https://github.com/strongt1me/ps5-cooling-system-center-pro/releases/latest/download/payload-manager.json` as the source, and it downloads the app from GitHub (with a SHA-256 check) |

## Thanks
To everyone whose work is in the app or makes it possible – the full list is in the app under "Credits" or Profile → Thanks. Especially:
- **earthonion** for Garlic SaveMgr, whose features gave the idea for the automatic backup and the ProsperoEden saved data (only the ideas were taken, no code),
- **drakmor** for ShadowMountPlus, through which the app ejects USB drives,
- **quer3q** for Kraken Mount, Dump Forge and AMPR EMU NG,
- **PSBrew** for MkPFS,
- **abcde6543** for PS5-NTFS-BROWSER,
- **gasb07** for PS4Mount,
- **itsPLK** for the Payload Manager,
- **John Törnblom** and the contributors of the PS5 payload SDK.

And to the testers who report bugs, send their logs and try test builds.

**Full Changelog**: https://github.com/strongt1me/ps5-cooling-system-center-pro/compare/v2.6.0...v2.7.0
