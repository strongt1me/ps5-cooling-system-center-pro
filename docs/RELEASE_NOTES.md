# PS5 Cooling & System Center – Pro v2.13.0

## Highlights
- **New games show up within 5 seconds** of ShadowMountPlus registering them – in the browser and in the fullscreen app, also on USB and M.2.
- **"Being registered" above the game list:** a freshly copied game folder is shown at once, and after 2 minutes without registration the app says so.
- **The fullscreen app asks the app much less often:** about 42 fewer requests a minute while it is open.
- **Deleting a game that was registered a moment ago** now always goes the right way (through ShadowMountPlus).

## New
### Game list
- A short change mark (`GET /api/v1/library/stamp`) is asked every 5 s; the whole list is loaded only when it changed. Before, the browser loaded the list once a minute and the fullscreen app every 30 s.
- A game folder copied into `homebrew` or `etaHEN/games` that ShadowMountPlus has not registered yet now stands above the list ("… is being registered by ShadowMountPlus …"). While it waits, the mark is asked every 2 s.
- If a folder is still not registered after 2 minutes, the hint says so and asks whether the copy is still running – otherwise files are probably missing. The fullscreen app reports it once.

### Fault finding
- `GET /api/v1/diag/requests` counts how often each route was asked in the last minute, per client, and where the app had the game list read again. Kept in memory only.

## Improvements
- Fullscreen app: all job cards (copy, convert, image, move/unpack, delete) and the queue now come in one request (`GET /api/v1/jobs/cards`) instead of six – every 10 s when idle, every second while a job runs.
- Fullscreen app: the list of background pictures is read only when it changed (new counter `backdrops_gen` in `GET /api/v1/status`), instead of every 5 s. A picture uploaded in the browser now shows after about a second.
- Undo for permissions survives a restart of the app, and the fullscreen app offers it also after the tile was closed in between.
- When the app deletes a game of ShadowMountPlus, it also removes the matching entry of Kraken Mount, so a later game with the same title ID is not taken for a Kraken Mount game.

## Fixes
- Every status request of the move/unpack job made the app read the game list and the list of ShadowMountPlus again, even with no job running – with the fullscreen app open that was every 10 s. Now it happens once per finished job.
- For a few seconds after registration, the delete plan could call a new game "installed by the console" instead of "ShadowMountPlus game". The app now asks ShadowMountPlus again as soon as the app database changes; if it still does not know a title registered in the last 5 minutes, it asks to try again in a few seconds.
- An old leftover in the cache of Kraken Mount no longer blocks deleting a ShadowMountPlus game in `homebrew`.

## Notes
- **Updating:** "Update now" in the app is enough (from v2.8.0 on). Otherwise send the new ELF to port 9021 and copy the tiles FAKE86921 and FAKE86922 from this release again (the fullscreen app must be closed for that), then reload an open web page once.
- **Correction to v2.12.0:** "new games after about 2 seconds" meant 2 s after ShadowMountPlus registered the game. Registering itself takes ShadowMountPlus some time (about 15–25 s after copying in the tests).
- **Tried on the console (firmware 12.00)** with a test copy of a PS5 game: the "being registered" hint after 0.03 s, the card right after registration, the 2-minute hint in the browser and in the fullscreen app, job cards while copying and deleting, a background picture switched in about a second; with the fullscreen app open, 84 instead of about 126 requests a minute.

## Downloads
| File | What it is for |
|---|---|
| `PS5_Cooling_System_Center_v2.13.0.elf` | The main program (send it to port 9021) |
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

**Full Changelog**: https://github.com/strongt1me/ps5-cooling-system-center-pro/compare/v2.12.0...v2.13.0
