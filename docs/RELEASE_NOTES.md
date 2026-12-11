# PS5 Cooling & System Center – Pro v2.11.0

## Highlights
- **Change permissions in the file manager:** a new "Permissions …" entry in the ⋯ menu of every file and folder.
- **The whole system can now be changed in the file manager** – no more "view only" for system folders and drives as a whole.
- **A clear warning in the system area of the console**, above the list and when deleting, so nobody changes something there by accident.

## New
### File manager: permissions
- "Permissions …" in the ⋯ menu shows the access rights of a file or folder (e.g. `rwxr-xr-x 755`) and changes them: as checkboxes for owner, group and others, as a number, or with **777**, **755** and **644**.
- For folders, the change can apply **to everything inside** as well. Folders keep the right to be opened wherever reading is allowed.
- The window always shows a warning: wrong permissions can make apps, games or saves unusable, and the app does not remember the old ones.
- Helps when a folder cannot be replaced otherwise ("access denied", also over FTP).
- Fullscreen app: actions menu → **Permissions** with 777/755/644 and "Also for everything inside".

### File manager: the whole system can be changed
- "/" and /mnt, the folders right below them and mounted drives as a whole (`/user`, `/system`, `/data`, `/mnt/usb0` …) can now be changed: new folder, upload, rename, move, delete, permissions.
- Everywhere except `/data`, USB, M.2 and NTFS a warning reads: **"Console system area: Everything can be changed here. A mistake can make games, apps, saves or the console itself unusable – please work carefully."** In the browser above the list, in the fullscreen app as a note card, and as an extra line in the question before deleting.
- Still locked: "/" itself, `/dev`, `/proc`, links and the folder of a USB or M.2 drive that is not plugged in. What the console itself keeps read-only, it still refuses.

## Notes
- **Please be careful in the system area.** Deleting or moving the wrong thing under `/system_data`, `/user` or `/system` can leave a console that no longer starts.
- **Updating:** "Update now" in the app is enough (from v2.8.0 on). Otherwise send the new ELF to port 9021 and copy the tiles FAKE86921 and FAKE86922 from this release again (the fullscreen app must be closed for that), then reload an open web page once.
- **Tried on the console (firmware 12.00):** the folder lists report the system area correctly, `/dev` stays locked, and permissions were changed in a test folder, also for everything inside.

## Downloads
| File | What it is for |
|---|---|
| `PS5_Cooling_System_Center_v2.11.0.elf` | The main program (send it to port 9021) |
| `FAKE86921.zip` | Fullscreen tile: copy the folder to `/data/homebrew/` |
| `FAKE86922.zip` | Browser tile: copy the folder to `/data/homebrew/` |
| `LIESMICH.txt` | Instructions (German) |
| `payload-manager.json` | List for itsPLK's Payload Manager: enter `https://github.com/strongt1me/ps5-cooling-system-center-pro/releases/latest/download/payload-manager.json` as the source, and it downloads the app from GitHub (with a SHA-256 check) |

## Thanks
A user suggested changing permissions in the file manager – thank you!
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

**Full Changelog**: https://github.com/strongt1me/ps5-cooling-system-center-pro/compare/v2.10.2...v2.11.0
