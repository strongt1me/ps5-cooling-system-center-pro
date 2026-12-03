# PS5 Cooling & System Center – Pro v2.4.0

## Highlights
- **Overheat protection (new, off by default):** the app can switch the console off when it gets too hot. Fast rule: the hottest sensor stays at or above 95 °C for 15 seconds (fan failed or blocked). Slow rule: 5 minutes at or above 85 °C while the fan already runs at 90 % or more (dust, no airflow). Limits and times can be set. Ten seconds before, a notice appears on the TV and a red bar in both interfaces; if the console cools down first, an all-clear follows. After a shutdown, the next start says that the protection stepped in.
- **Drive temperatures:** the drive telemetry (System → extra queries) shows the temperature of USB drives (SCSI LOG SENSE, otherwise SMART) and the M.2 expansion's own sensor. It asks only while the page is open, one command at a time, and never during or shortly after an eject.
- **Kraken Mount 0.4.4:** it releases its mounts itself when the console powers off and ends games from USB drives before rest mode (before, the console could hang while powering off). Also new there: a "Files" tab, scan rules per folder and notices in 27 languages. The app's change that keeps Kraken Mount off ShadowMountPlus's port is adapted to the new version.
- **Kraken Mount and Dump Forge tiles are back:** whoever started Kraken Mount or Dump Forge on their own got no tile, because the app kept their place taken for good. Now it holds it only while it starts the program itself.

## New
- **Hint when Kraken Mount holds ShadowMountPlus's port:** if a copy without the app's change runs (for example a 0.4.4 that app 2.3.2 still loaded, or one sent by hand), both interfaces say on the KrakenMount page: "Kraken Mount answers on ShadowMountPlus's port … turn it off and on again".
- **Dump Forge without the console maker's name:** the embedded version 0.6.1 is changed so that its web page and messages say "official"; its packed self copy too. Only the root certificate used to check the official update server keeps the name; changing it would break the check.

## Improvements
- **Fullscreen app, a game's extras window:** for a packed game it shows the last check and start hints, for an unpacked one the reason. A running job can be cancelled right under the heading, and a long result runs over up to four lines instead of being cut off.
- **Payload Manager 0.6.5:** the new categories of the store list ("Games", "Files & Saves", "Monitoring & Debugging") are translated in both interfaces.
- **Fan curve:** `GET /api/v1/fan/curve` shows the curve with the target and profile the control really uses (game rule, night target).
- **Web interface:** a changed bind address takes effect at once.
- **Documents:** README, manual, FAQ and LIESMICH say in all seven languages when ShadowMountPlus and Kraken Mount may run side by side: only when Kraken Mount is switched on in the app, not as a separately sent payload.
- libdeflate 1.27 (faster when packing, same output).

## Fixes
- With the old pattern, Kraken Mount 0.4.4 would have taken the app's connections meant for ShadowMountPlus; the port change now finds every version, and the build stops if it is missing.
- No answer at all on ShadowMountPlus's port no longer counts as "ShadowMountPlus is back". Before, the log said so even on a console without ShadowMountPlus, and during a Kraken Mount scan the app could have sent it jobs.
- Kraken Mount cannot be stopped while a job of its "Files" tab runs; the app's message now says so.
- Requests with `Transfer-Encoding` are refused with 411; setting the target answers 409 when the operating mode just changed; the configuration import takes only valid IPv4 addresses.
- File manager, play time, PS4Mount and saves: deleting stops at an eject, a cancelled save backup is called "cancelled", PS4 titles block the batch registration, dates in the fullscreen extras window are in the right time zone.
- Translations: new messages in six languages; "5 s ago", "just loaded", "already there"; the date of the last protective shutdown in the chosen language.

## Notes
- **After the update, turn Kraken Mount off and on once if it is running:** a Kraken Mount 0.4.4 loaded with v2.3.2 otherwise keeps holding ShadowMountPlus's port. The KrakenMount page points this out.
- **Tried on the Slim:** Kraken Mount 0.4.4 runs with the app's change (port 10101 free, 24 games), for the copy loaded with v2.3.2 the app reported the taken port, and after turning it off and on no longer. Drive temperature: a USB SSD reports 45 °C through SMART (48 °C under load), a stick reports none and is not asked again for 30 minutes, the M.2 reports 56 °C idle and up to 63 °C under sustained writing; the kernel log stays quiet. Dump Forge without the maker's name: an FPKG job (1.67 GB → 786 MB) passed the thorough check, and the self copy was saved.
- **Not tried:** a real shutdown by the overheat protection (checked in the fan simulation with eleven runs); a real power-off or rest mode with Kraken Mount 0.4.4; a USB extended storage (`/mnt/ext0`); the drive temperature and the extras window of the fullscreen app on a TV.
- **Kraken Mount's page (port 8097):** no password, as before. To keep it away from the home network, set `web_ui = "loopback"` in its settings; the button "Kraken Mount web interface" then opens it only in the console's browser.
- A file `ps5-dump-forge-0.6.1-ps5.elf` from Dump Forge's release in one of the app's folders has a different checksum and is not used; a newer version fetched with the button stays unchanged.
- **Tested on the PC:** 55 host tests with the fan simulation and 409 tests of the fullscreen app.
- Send the new ELF to port 9021 and copy the tiles FAKE86921 and FAKE86922 from this release again (the fullscreen app must be closed for that). After that, reload an open web page once.

## Downloads
| File | What it is for |
|---|---|
| `PS5_Cooling_System_Center_v2.4.0.elf` | The main program (send it to port 9021) |
| `FAKE86921.zip` | Fullscreen tile: copy the folder to `/data/homebrew/` |
| `FAKE86922.zip` | Browser tile: copy the folder to `/data/homebrew/` |
| `LIESMICH.txt` | Instructions (German) |
| `payload-manager.json` | List for itsPLK's Payload Manager: enter `https://github.com/strongt1me/ps5-cooling-system-center-pro/releases/latest/download/payload-manager.json` as the source, and it downloads the app from GitHub (with a SHA-256 check) |

## Thanks
To everyone whose work is in the app or makes it possible – the full list is in the app under "Credits" or Profile → Thanks. Especially **quer3q** for Kraken Mount, Dump Forge and AMPR EMU NG, **itsPLK** for the Payload Manager, **drakmor** for ShadowMountPlus, **phantomptr** for ps5upload (the way to a USB drive's temperature), **abcde6543** for PS5-NTFS-BROWSER, **gasb07** for PS4Mount, and **John Törnblom** and the contributors of the PS5 payload SDK.

**Full Changelog**: https://github.com/strongt1me/ps5-cooling-system-center-pro/compare/v2.3.2...v2.4.0
