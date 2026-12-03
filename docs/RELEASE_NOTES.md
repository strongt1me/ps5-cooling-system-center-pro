# PS5 Cooling & System Center – Pro v2.4.1

## Highlights
- **Power options with the console's own message:** Rest Mode, Restart and Turn off in the app (browser and fullscreen) now take the same path as the PS5's power menu. The console shows its message ("The PS5 is entering rest mode", "… is restarting", "… is turning off"), logs the users out and closes its plugins before it changes state. Before, the app called only the last step directly – no message, no logout.
- **Turn off really turns off:** the button acts like a long press of the power button, so the console switches off completely even when rest mode is enabled in its power settings.

## Improvements
- Rest Mode goes through the power menu only when the app knows that rest mode is enabled; otherwise, and whenever the system UI refuses Rest Mode or Turn off, the app triggers it directly as before.
- If the system UI accepted Turn off or Restart but the console is still running two minutes later (for example while a system update is being prepared), the log says so (`power_not_done`). A refused restart is now reported in the log and in the app's answer; before, the call threw its answer away.
- Unchanged on purpose: the overheat protection still switches off directly, without waiting for anything, and Safe Mode works as before.
- Manual (seven languages): the power options section describes the message.

## Notes
- **Tried on the Pro (FW 12.00, rest mode enabled):** Rest Mode, Restart and Turn off with the app buttons. Each time the message appeared on the TV, and the kernel log shows the power menu's sequence. Waking up and switching on with the PS button worked afterwards.
- **Tested on the PC:** 55 host tests with the fan simulation.
- Send the new ELF to port 9021 and copy the tiles FAKE86921 and FAKE86922 from this release again (the fullscreen app must be closed for that). After that, reload an open web page once.

## Downloads
| File | What it is for |
|---|---|
| `PS5_Cooling_System_Center_v2.4.1.elf` | The main program (send it to port 9021) |
| `FAKE86921.zip` | Fullscreen tile: copy the folder to `/data/homebrew/` |
| `FAKE86922.zip` | Browser tile: copy the folder to `/data/homebrew/` |
| `LIESMICH.txt` | Instructions (German) |
| `payload-manager.json` | List for itsPLK's Payload Manager: enter `https://github.com/strongt1me/ps5-cooling-system-center-pro/releases/latest/download/payload-manager.json` as the source, and it downloads the app from GitHub (with a SHA-256 check) |

## Thanks
To everyone whose work is in the app or makes it possible – the full list is in the app under "Credits" or Profile → Thanks. Especially **quer3q** for Kraken Mount, Dump Forge and AMPR EMU NG, **itsPLK** for the Payload Manager, **drakmor** for ShadowMountPlus, **abcde6543** for PS5-NTFS-BROWSER, **gasb07** for PS4Mount, and **John Törnblom** and the contributors of the PS5 payload SDK.

**Full Changelog**: https://github.com/strongt1me/ps5-cooling-system-center-pro/compare/v2.4.0...v2.4.1
