# PS5 Cooling & System Center – Pro v2.12.0

## Highlights
- **A payload uploaded from the PC shows up in the list at once** – no more reloading the page.
- **Drag & drop:** ELF files can be dragged from the PC straight onto "Saved payloads".
- **Undo for permissions** in the file manager.
- **New games appear in the game list after about 2 seconds** instead of up to 15.

## New
### Payloads
- After "Import from PC" the new payload is in the list right away. Before, it only appeared after reloading the page. This also applies to payloads that arrive through the file manager, FTP or the payload store, and to the fullscreen app.
- On a PC, `.elf` files can be dragged onto "Saved payloads" – the same as "Import from PC" (it asks before replacing a file with the same name).

### File manager: undo permissions
- The app remembers the old permissions of the last change – the entry itself and, with "Also for everything inside", every file and folder in it (up to 50,000 entries).
- Browser: after a change the window stays open with the result and **"Undo: back to …"**; opening the permissions of the same entry later offers it again. Fullscreen app: **"Undo"** at the top of the permissions menu.
- Only the same entry is restored: if it was moved, deleted or is on another drive meanwhile, the app refuses. A restart of the app forgets the record.

### Game list
- A game that ShadowMountPlus registers after copying it via the file manager or FTP now appears after about 2 seconds instead of up to 15. The app only looks at a small change counter of the console's app database and reads the list again when it changes.

## Notes
- **Updating:** "Update now" in the app is enough (from v2.8.0 on). Otherwise send the new ELF to port 9021 and copy the tiles FAKE86921 and FAKE86922 from this release again (the fullscreen app must be closed for that), then reload an open web page once.
- **Tried on the console (firmware 12.00):** a payload dropped in the PC browser was in the list after 1.2 s; permissions of a test folder with subfolders were changed and undone exactly; without changes the game list is still read only every 15 s.

## Downloads
| File | What it is for |
|---|---|
| `PS5_Cooling_System_Center_v2.12.0.elf` | The main program (send it to port 9021) |
| `FAKE86921.zip` | Fullscreen tile: copy the folder to `/data/homebrew/` |
| `FAKE86922.zip` | Browser tile: copy the folder to `/data/homebrew/` |
| `LIESMICH.txt` | Instructions (German) |
| `payload-manager.json` | List for itsPLK's Payload Manager: enter `https://github.com/strongt1me/ps5-cooling-system-center-pro/releases/latest/download/payload-manager.json` as the source, and it downloads the app from GitHub (with a SHA-256 check) |

## Thanks
Users suggested the immediate payload list, dragging payloads onto the page and undo for permissions – thank you!
To everyone whose work is in the app or makes it possible – the full list is in the app under "Credits" or Profile → Thanks. Especially:
- **quer3q** for Kraken Mount, AMPR EMU NG and Dump Forge,
- **drakmor** for ShadowMountPlus,
- **BlackBearReloaded** for the ProsperoStore and ps5-homebrew-ui, on which the fullscreen app is built,
- **itsPLK** for the Payload Manager,
- **PSBrew** for MkPFS,
- **abcde6543** for PS5-NTFS-BROWSER,
- **gasb07** for PS4Mount,
- **John Törnblom** and the contributors of the PS5 payload SDK.

And to the testers who report bugs, send their logs and try test builds.

**Full Changelog**: https://github.com/strongt1me/ps5-cooling-system-center-pro/compare/v2.11.0...v2.12.0
