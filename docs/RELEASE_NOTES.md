# PS5 Cooling & System Center – Pro v2.10.0

## Highlights
- **AMPR EMU NG 0.5.3.**
- **Kraken Mount 0.4.5.**
- **Games run through KrakenMount get the app's newest AMPR EMU NG**, also without internet.

## New
- Before it starts Kraken Mount, the app puts AMPR EMU NG 0.5.3 into `/data/krakenmount/ampr/` (without internet Kraken Mount stayed on 0.5.1). A file you put there yourself and a newer version stay untouched.

## Improvements
- **AMPR EMU NG 0.5.3** (0.5.3 and 0.5.2 are included): according to its release notes, some games stored as a folder no longer crash on every second start, and the debug build names the file when a read fails.
- **Kraken Mount 0.4.5:** according to its release notes, leftover mounts that cannot be removed after quitting a game no longer block starting, quitting and scanning. It now appears as `kraken-mount.elf` in the process list.

## Notes
- **Updating:** from v2.8.0 on, "Update now" in the app is enough. Otherwise send the new ELF to port 9021 and copy the tiles FAKE86921 and FAKE86922 from this release again (the fullscreen app must be closed for that), then reload an open web page once.
- **If Kraken Mount is running**, switch it off and on once in the KrakenMount tab: only then do 0.4.5 and AMPR EMU NG 0.5.3 take over.
- **Tried on the console (firmware 12.00):** on two consoles the app put AMPR EMU NG 0.5.3 into Kraken Mount's folder and Kraken Mount 0.4.5 kept it; a PS5 game ran through KrakenMount with it.
- **Not tried here:** the crash fix of AMPR EMU NG 0.5.3 itself.

## Downloads
| File | What it is for |
|---|---|
| `PS5_Cooling_System_Center_v2.10.0.elf` | The main program (send it to port 9021) |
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

**Full Changelog**: https://github.com/strongt1me/ps5-cooling-system-center-pro/compare/v2.9.0...v2.10.0
