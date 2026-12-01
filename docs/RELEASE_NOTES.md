# PS5 Cooling & System Center – Pro v2.3.1

## Highlights
- **A release of fixes.** The whole app, browser and fullscreen, went through another audit: code review, binary analysis, fuzzing, static analysis and a tour of both interfaces in all seven languages. What it found was then tried on both consoles. About 70 points are fixed; there is nothing new to learn.
- **Packing with a "tested profile" works again.** The plan for a built-in profile – the default – never arrived: the app refused the request, and the fullscreen app showed "Calculating …" forever.
- **PS4Mount leaves games on an extended storage alone.** PS4 games installed on an extended storage (`/mnt/ext0`, `/mnt/ext1`) did not count as installed; PS4Mount could register such a game as its own and remove it later. Both are blocked now.
- **"Reset fake sign-in" really resets it.** Six entries stayed behind at every reset, and a user on place 2 to 16 stayed "signed in". The reset now clears the entries of the user's own place as well and puts the offline account's flags back.

## Fixes
### Fullscreen app
- **No more cut texts:** the description of the focused row (settings, plans of the game tools, extras) takes a second line when one is not enough, and so do the status line of the KrakenMount tab and the target line of the Disc tab. "Most played" shows the peak temperature before the date. Labels that were cut in French, English, Spanish, Italian, Swedish or Russian got shorter wordings.
- The focus stays on its entry in "Already loaded", "Files" and the Disc tab when a row above it comes or goes (the Square button used to hit the neighbour).
- Menus do what they showed when they were opened (start or stop the queue, drive on or off, start or stop Kraken Mount); "Add payload" takes the file whose name stood in the menu.
- Checking for a new AMPR EMU NG (up to three minutes) no longer stops temperatures and input.
- Unpacking with the old switch "Delete the image afterwards" asks before it deletes; "Reload" for saves and backups really reloads; the kernel log goes on after the app was restarted while the tile is open.
- Disc → Dump settings: without a target it reads "— choose target —" (it showed the first drive and stored nothing).
- The offline account is activated by the user's place, as in the browser; two users with the same name show their place.
- A cancelled dump reads "CANCELLED", one left behind "UNFINISHED"; store categories carry the names of the browser app and are translated in every language.

### Installing without a network
- Only the console's own word confirms an installation. Everything else ends as "done, not confirmed" with a note, instead of "confirmed" because the title already stands in the console's list.
- If the console no longer has the task a minute after the call and nothing is in the list, that is an error at once, not a wait until the time limit.

### Saves
- Backing up and reading out no longer create folders under the mount point of a drive that was pulled (that is: on the system partition); checking, restoring, importing and deleting a ZIP file read a stick only through the drive lock.
- Deleting with a backup target failed for a title whose folders hold no file; it is deleted without a backup now, with a note. More than 400 titles at once are refused instead of being cut silently.

### Games, packing, cooling
- **ShadowMountPlus games after a change of the clock:** games mounted through the app were forgotten when the console's clock was set and the app restarted; they stayed mounted and later starts met "Device busy".
- The AMPR index is not rebuilt in an image that holds LZ4 or zstd packs (the game no longer found its files afterwards).
- The media tile is only noted as done when it is really there.
- Cooling performance: a week from the future (the clock ran ahead for a moment) swallowed every later reading.
- A damaged index of zstd packs could lead to undefined behaviour in the error message (found by fuzzing).
- PS4Mount takes a choice of update or add-on only while it runs; a folder list that is too long is refused instead of being cut.
- Smaller points: truthful texts after a cancelled dump and for "Dump Forge stopped", the tenth disc image of the same name no longer overwrites the first, a half-written history line is taken back, the name of a built-in profile picture is translated.

## Notes
- **On the console:** the Slim and the Pro ran this state. Tried there: resetting the fake sign-in on place 1 and place 2 (Slim), a change of the clock with a held game (Pro), the fullscreen tile on the TV (Slim), installing a PS4 package of 1.8 GB without a network (Slim), and on the Pro the packing plan with a tested profile, PS4Mount choices while it is off, a folder list that is too long and a save check.
- **Not tried on a console:** the block for PS4 games installed on an extended storage and the refusal of the AMPR index in an image with packs.
- **Several users and the fake sign-in:** np-fake-signin writes to the entries of place 1 as well, whoever is signed in. After writing or resetting it as another user, write the fake sign-in of the user on place 1 again.
- **Tested on the PC:** 51 host tests with the fan simulation, 409 tests of the fullscreen app, 16 fuzzers, static analysis of all source files, and the browser interface in all seven languages without a script error.
- Send the new ELF to port 9021 and copy the tiles FAKE86921 and FAKE86922 from this release again (the fullscreen app must be closed for that). After that, reload an open web page once.

## Downloads
| File | What it is for |
|---|---|
| `PS5_Cooling_System_Center_v2.3.1.elf` | The main program (send it to port 9021) |
| `FAKE86921.zip` | Fullscreen tile: copy the folder to `/data/homebrew/` |
| `FAKE86922.zip` | Browser tile: copy the folder to `/data/homebrew/` |
| `LIESMICH.txt` | Instructions (German) |
| `payload-manager.json` | List for itsPLK's Payload Manager: enter `https://github.com/strongt1me/ps5-cooling-system-center-pro/releases/latest/download/payload-manager.json` as the source, and it downloads the app from GitHub (with a SHA-256 check) |

## Thanks
To everyone whose work is in the app or makes it possible – the full list is in the app under "Credits" or Profile → Thanks. Especially **quer3q** for Kraken Mount, Dump Forge and AMPR EMU NG, **itsPLK** for the Payload Manager, **drakmor** for ShadowMountPlus, **abcde6543** for PS5-NTFS-BROWSER, **gasb07** for PS4Mount, and **John Törnblom** and the contributors of the PS5 payload SDK.

**Full Changelog**: https://github.com/strongt1me/ps5-cooling-system-center-pro/compare/v2.3.0...v2.3.1
