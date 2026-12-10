# PS5 Cooling & System Center – Pro v2.10.1

## Highlights
- **"Update now" is easy to find:** it sits at the bottom left of the sidebar, where the version is shown.
- **Opening the app looks for a new version** – no button press needed.
- **Cooling page:** the large empty area next to the operating mode is gone.

## New
- If there is a newer version, the version number at the bottom left of the web page turns into the button **Update now** (with "old → new" version; during the download it shows the progress). It stays after "Later".
- The fullscreen app has the same entry at the bottom of its sidebar and names the new version in the header.
- Opening the web page or the fullscreen app starts a search on its own: at most every ten minutes, and only if "Check for new versions" is switched on.

## Improvements
- Cooling page: the switches for the mute button display, for pausing a game in the background and for the search for new versions moved into the "Target temperature" card (section "More settings"). Both cards are now equally high.

## Notes
- **Updating:** from v2.8.0 on, "Update now" in the app is enough (in v2.10.0 and older it is in the note at the top of the page). Otherwise send the new ELF to port 9021 and copy the tiles FAKE86921 and FAKE86922 from this release again (the fullscreen app must be closed for that), then reload an open web page once.
- **Tried on the console (firmware 12.00):** on two consoles the new page is delivered and opening it starts a search. On a console running v2.10.0, opening the app found v2.10.1 and "Update now" appeared in the web page and in the fullscreen app.

## Downloads
| File | What it is for |
|---|---|
| `PS5_Cooling_System_Center_v2.10.1.elf` | The main program (send it to port 9021) |
| `FAKE86921.zip` | Fullscreen tile: copy the folder to `/data/homebrew/` |
| `FAKE86922.zip` | Browser tile: copy the folder to `/data/homebrew/` |
| `LIESMICH.txt` | Instructions (German) |
| `payload-manager.json` | List for itsPLK's Payload Manager: enter `https://github.com/strongt1me/ps5-cooling-system-center-pro/releases/latest/download/payload-manager.json` as the source, and it downloads the app from GitHub (with a SHA-256 check) |

## Thanks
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

**Full Changelog**: https://github.com/strongt1me/ps5-cooling-system-center-pro/compare/v2.10.0...v2.10.1
