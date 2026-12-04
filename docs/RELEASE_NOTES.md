# PS5 Cooling & System Center – Pro v2.5.3

## Highlights
- **No eject while a running game has the drive mounted:** If ShadowMountPlus has mounted a USB drive into the sandbox of a running game (it does that for games with a fakelib or a backport), the app no longer ejects it. It says which game holds the drive: close the game first, then eject.
- **USB drives get no command without a switch of their own:** The temperature query to USB drives hangs on the extra query **"USB drive temperature"** (System → Extra queries, in the browser and in the fullscreen app). It is off after the update.

## Improvements
### Eject
- **Why:** A tester on firmware 4.03 reported crashes when ejecting a USB drive since v2.4.0. His log shows one eject the console did not survive. Only then a game was running, and only then ShadowMountPlus 1.7beta12 had the drive mounted in that game's sandbox. Neither ShadowMountPlus nor the app checked for that. The same drive ejected fine a few hours later with no game running.
- The app now holds the eject back in that state, with and without ShadowMountPlus, before anything is asked to cut the drive off: "The running game or app … has this drive mounted (…). Close it first, then eject." The console's own programs and the app's two tiles never hold an eject back.
- **Eject goes through ShadowMountPlus.** Only when ShadowMountPlus is not running does the app eject itself, and then step by step the way ShadowMountPlus 1.7beta12 does: the same check of the mount, its checks twice (on the request and right before the console is asked), and no eject while the console is going into rest mode or switching off.
- Without the new switch "USB drive temperature" the app sends no command to any USB drive, as before v2.4.0. "Full", the diagnostics buttons and an imported profile do not switch it on. The temperature of the M.2 expansion stays with "Drive telemetry".
- The disc watcher does not ask the disc drive while a USB drive is being ejected and for a minute after it.
- The search for NTFS drives does not open a disk the console has ejected until it is unplugged or mounted again.
- Before every eject the log says how often the app has asked USB drives for their temperature, and when it last did.

## Notes
- **Tried by the tester (firmware 4.03, ShadowMountPlus 1.7beta12) with a test build:** Ejecting works again, with a USB stick and a USB SSD, at the front and the rear ports.
- **Not proven:** that the mount in the game's sandbox is the cause of the crash. One case in one log does not prove it.
- **Also tried by the tester (firmware 4.03), reported after the release:** the eject without ShadowMountPlus works, with a USB SSD at the rear and a USB stick at the front. On firmware 12.00 this path has not been tried.
- **Do not eject a drive while another program still writes to it.** The app refuses when it sees an open file on the drive, and names the program.
- v2.5.2 was online for a few hours on 04.12.2026 and was withdrawn. Its content is part of this version.
- Send the new ELF to port 9021 and copy the tiles FAKE86921 and FAKE86922 from this release again (the fullscreen app must be closed for that). After that, reload an open web page once.

## Downloads
| File | What it is for |
|---|---|
| `PS5_Cooling_System_Center_v2.5.3.elf` | The main program (send it to port 9021) |
| `FAKE86921.zip` | Fullscreen tile: copy the folder to `/data/homebrew/` |
| `FAKE86922.zip` | Browser tile: copy the folder to `/data/homebrew/` |
| `LIESMICH.txt` | Instructions (German) |
| `payload-manager.json` | List for itsPLK's Payload Manager: enter `https://github.com/strongt1me/ps5-cooling-system-center-pro/releases/latest/download/payload-manager.json` as the source, and it downloads the app from GitHub (with a SHA-256 check) |

## Thanks
To everyone whose work is in the app or makes it possible – the full list is in the app under "Credits" or Profile → Thanks. Especially **drakmor** for ShadowMountPlus, through which the app ejects USB drives, **quer3q** for Kraken Mount, Dump Forge and AMPR EMU NG, **abcde6543** for PS5-NTFS-BROWSER, **gasb07** for PS4Mount, **itsPLK** for the Payload Manager, and **John Törnblom** and the contributors of the PS5 payload SDK. And to the testers who report crashes, send their logs and try test builds.

**Full Changelog**: https://github.com/strongt1me/ps5-cooling-system-center-pro/compare/v2.5.1...v2.5.3
