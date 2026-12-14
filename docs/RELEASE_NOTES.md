# PS5 Cooling & System Center – Pro v2.14.0

## Highlights
- **Kraken Mount 0.5.1 plays PS4 games:** PS4 game folders, images and fake-signed PS4 game packages (`.pkg`) run without installation – from the internal SSD, USB and now also the M.2 SSD.
- **PS4 games from the M.2 SSD:** a PS4 package on the M.2 now starts instead of failing with 0x80b2150f. The fix comes from this project and is part of Kraken Mount 0.5.1, together with three more.
- **PS4Mount is no longer part of the app.** A new card hands old PS4Mount games over to Kraken Mount in one step.
- **Copy and convert PS4 games for Kraken Mount** onto any drive, in the browser and in the fullscreen app.

## New
### Kraken Mount and PS4 games
- Kraken Mount 0.4.5 → **0.5.1**: PS4 game folders and images are registered like PS5 games, a fake-signed PS4 game package without installation. Update and DLC packages appear in the "Install" tab of Kraken Mount's web page. The app shows such games as "PS4-PKG" in the KrakenMount tab. At start Kraken Mount shows the list of its last scan right away, and homebrew with a PPSA or CUSA title ID can write to USB drives and the M.2 again.
- **Fixes from this project in Kraken Mount 0.5.1:** for a package outside the paths the console accepts at launch (the M.2 is `/mnt/ext1`), Kraken Mount enters its mount point `/user/app/<title ID>/app.pkg` (quer3q/kraken-mount#163). USB and internal SSD are unchanged.
- Three more fixes from this project are in 0.5.1, too: installed PS4 games without metadata files (extended storage, FW 13.60) get their name and pictures from their `app.pkg` (quer3q/kraken-mount#165), and below firmware 6.00 Kraken Mount no longer uses InstallAll, which made the console flag its app database as corrupted on 4.50 and 5.50 (quer3q/kraken-mount#166). Before rest mode it now also releases PS4 packages on USB drives, which stayed mounted while their drive powered off (quer3q/kraken-mount#168); a PS4 game running from USB is closed first, like PS5 games from USB.
- **Copy and convert to "B · Playable with Kraken Mount"** now also works for PS4 games, onto every drive. For ShadowMountPlus and as a backup, the image of a PS4 game (folder or image) still goes to USB or M.2 only.

### Handing over old PS4Mount games
- The KrakenMount tab shows the card "Old PS4Mount games". "Hand over to Kraken Mount" removes the old registration of each game and moves the game, its updates and add-ons on the same drive into `Kraken-Games/<name> [<title ID>]/`; Kraken Mount then registers it again. Without the hand-over, the old tiles no longer start after a restart of the console. Before it starts, a window names the games and what is deleted (the old tiles, PS4Mount's holding folders and record files); the packages are only moved.

## Improvements
- Fullscreen app, System → Console: the switches "App update", "Display via the microphone button" and "Pause the game in the background" now show their real state right away, also when the app was opened directly in the System tab.
- "Pause the game in the background" and "Display via the microphone button" moved to System → "More settings".
- The newest AMPR EMU NG of the app (0.5.3) goes into a finished image with packs, through Dump Forge's edit job, and is read back to check it.
- Dump Forge 0.6.3 → **0.6.4**. A boot program `.bin` directly in the game folder stays loose when packing.
- Deleting very large folders: the window and the job card count files and folders, the bar moves with both, and counting has a limit of 60 s.
- A Kraken Mount that was sent on its own keeps its own settings file, so the app's tiles in `homebrew` start without ShadowMountPlus, too.
- Copying and deleting folders with a very large number of files no longer freezes the page: counting is the first step of the job and can be cancelled.
- The switch for update checks is now under System and is called "Search for new PS5 Cooling & System Center versions".

## Fixes
- The KrakenMount tab names drives as the rest of the app does ("Internal SSD", usb0, usb1 …, "M.2 expansion"), no longer "USB 1" for usb0.
- Closing the browser opened from the fullscreen app with a long press on O brings the fullscreen app back (only if it is still running) instead of ending on the home screen.
- Convert with "Original afterwards": if putting the newest NG into the image failed after Dump Forge had accepted the edit, the original could be deleted. Now the app reads the image back and keeps the original if it is not certainly intact.
- Paste from the clipboard list: the list is only forgotten when the copy has finished, no longer also after "not enough space" or a cancel while counting.
- 16 messages of Kraken Mount, the NG in the image and "long press O" were not translated yet.
- A Kraken Mount PS4 game was taken for an installed game in some places. With Kraken Mount switched off or busy, "Delete game" could have let the console uninstall it; now it refuses and says why, as for every Kraken Mount game.
- Fullscreen app: target B no longer says "not on the M.2 expansion" for PS4 games.
- File manager in the browser: "Paste here" stays locked while the pasted copy is running.
- File manager, move on the same drive: the job no longer counts the moved folder a second time after renaming it (that count had no time limit and could not be cancelled).
- File manager, free space check: entries that are only renamed on the same drive no longer count towards the space needed, so moving a big folder within a drive is no longer refused with "not enough space".
- Delete: if a folder could not be read while counting, the window shows the numbers as "at least".
- Copy a PS4 game for ShadowMountPlus (target A): only onto USB or M.2, no longer into the console's own storage, the same rule as for converting (a PS4 title mounted from there crashes the console).
- File manager in the browser: after a failed or cancelled paste the clipboard list stays and can be pasted again.
- Old PS4Mount games that are still mounted until the console restarts show their label again in the library without ShadowMountPlus.

## Notes
- **Updating:** "Update now" in the app is enough (from v2.8.0 on). Otherwise send the new ELF to port 9021 and copy the tiles FAKE86921 and FAKE86922 from this release again (the fullscreen app must be closed for that), then reload an open web page once.
- **Tried on the console (firmware 12.00):** PS4 packages from USB and the M.2 SSD, a PS4 image from the internal SSD and from the M.2 SSD, and a PS4 folder from the internal SSD and from the M.2 SSD all started and ran (test copies); the hand-over of old PS4Mount games including updates and add-ons, with the new question before it (cancel and hand over, in the browser and in the fullscreen app); DLC of a handed-over game installed through Kraken Mount's "Install" tab; rest mode with a PS4 package on USB, and unplugging the USB drive without ejecting, while idle and while a PS4 game ran from it (only a drive missing for longer than 300 s is untested).
- With ShadowMountPlus running, Kraken Mount only searches the `Kraken-Games` folders.

## Downloads
| File | What it is for |
|---|---|
| `PS5_Cooling_System_Center_v2.14.0.elf` | The main program (send it to port 9021) |
| `FAKE86921.zip` | Fullscreen tile: copy the folder to `/data/homebrew/` |
| `FAKE86922.zip` | Browser tile: copy the folder to `/data/homebrew/` |
| `LIESMICH.txt` | Instructions (German) |
| `payload-manager.json` | List for itsPLK's Payload Manager: enter `https://github.com/strongt1me/ps5-cooling-system-center-pro/releases/latest/download/payload-manager.json` as the source, and it downloads the app from GitHub (with a SHA-256 check) |

## Thanks
To everyone whose work is in the app or makes it possible – the full list is in the app under "Credits" or Profile → Thanks. Especially:
- **quer3q** for Kraken Mount, AMPR EMU NG and Dump Forge,
- **gasb07** for PS4Mount, whose PS4 fake install lives on in Kraken Mount,
- **drakmor** for ShadowMountPlus,
- **BlackBearReloaded** for the ProsperoStore and ps5-homebrew-ui, on which the fullscreen app is built,
- **itsPLK** for the Payload Manager,
- **PSBrew** for MkPFS,
- **abcde6543** for PS5-NTFS-BROWSER,
- **John Törnblom** and the contributors of the PS5 payload SDK.

And to the testers who report bugs, send their logs and try test builds.

**Full Changelog**: https://github.com/strongt1me/ps5-cooling-system-center-pro/compare/v2.13.0...v2.14.0
