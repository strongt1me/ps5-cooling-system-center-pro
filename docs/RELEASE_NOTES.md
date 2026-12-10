# PS5 Cooling & System Center – Pro v2.10.2

## Highlights
- **See what is new before updating:** "Update now" first lists the highlights of the new version.
- **A new version is announced once** by a notice at the top left of the console – even when the app is not open.
- **Fullscreen app:** "Update now" is also the first entry of the Options menu, reachable from every page.

## New
- The question of "Update now" first shows "New in v…" with the points under "Highlights" of the release text on GitHub – in the web interface and in the fullscreen app; in German when the app is set to German, otherwise in English.
- If the daily search finds a new version, the console announces it once at the top left. If the open app has already shown it, no notice follows.
- Every search writes a line to the log, with what started it (daily, on opening, button).
- Fullscreen app: "Update now" heads the Options menu, so the sidebar is no longer needed for it; the header names the Options button next to the new version.

## Improvements
- The hint of "Check for new versions" mentions the search on opening and the console notice, now also translated.
- New screenshots in the manual (7 languages) and the README, with the new cooling page and the current version.

## Notes
- **Updating:** from v2.8.0 on, "Update now" in the app is enough (in v2.10.0 and older it is in the note at the top of the page). Otherwise send the new ELF to port 9021 and copy the tiles FAKE86921 and FAKE86922 from this release again (the fullscreen app must be closed for that), then reload an open web page once.
- **Tried on the console (firmware 12.00):** with a test build that called itself v2.10.0, the daily search found v2.10.1, the console showed the notice once, and "Update now" headed the Options menu of the fullscreen app. The console reads the highlights from the release text on GitHub correctly (German and English). On the Slim, updating from v2.10.1 to v2.10.2 showed "New in v2.10.2".

## Downloads
| File | What it is for |
|---|---|
| `PS5_Cooling_System_Center_v2.10.2.elf` | The main program (send it to port 9021) |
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

**Full Changelog**: https://github.com/strongt1me/ps5-cooling-system-center-pro/compare/v2.10.1...v2.10.2
