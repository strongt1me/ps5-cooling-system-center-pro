# PS5 Cooling & System Center – Pro v2.15.1

## Highlights
- **Deleting games installed from a disc, the store or a package works again:** the console uninstalls them, as its own "Delete" does.

## Fixes
- **Games installed from a disc, the store or a package:** ShadowMountPlus has listed them too since 1.7-beta4, and the delete plan took them for its games. On the internal SSD it refused ("a place where the app deletes nothing"); on the M.2 expansion it would have deleted only the file `app.pkg` instead of letting the console uninstall the game. Now the console uninstalls them as in its own "Delete" menu, with their updates and add-ons; the saves stay. Images of ShadowMountPlus and games of Kraken Mount are deleted as before.

## Notes
- **Updating:** "Update now" in the app is enough (from v2.8.0 on). Otherwise send the new ELF to port 9021 and copy the tiles FAKE86921 and FAKE86922 from this release again (the fullscreen app must be closed for that), then reload an open web page once.
- **Tried on the console (firmware 12.00):** the delete plan named four installed games "uninstalled by the console", an image of ShadowMountPlus and a game of Kraken Mount stayed as before; a PS4 disc game on the internal SSD and a test game installed on the M.2 expansion were uninstalled this way and left nothing behind; the saves stayed unchanged.

## Downloads
| File | What it is for |
|---|---|
| `PS5_Cooling_System_Center_v2.15.1.elf` | The main program (send it to port 9021) |
| `FAKE86921.zip` | Fullscreen tile: copy the folder to `/data/homebrew/` |
| `FAKE86922.zip` | Browser tile: copy the folder to `/data/homebrew/` |
| `LIESMICH.txt` | Instructions (German) |
| `payload-manager.json` | List for itsPLK's Payload Manager: enter `https://github.com/strongt1me/ps5-cooling-system-center-pro/releases/latest/download/payload-manager.json` as the source, and it downloads the app from GitHub (with a SHA-256 check) |

## Thanks
To everyone whose work is in the app or makes it possible – the full list is in the app under "Credits" or Profile → Thanks. Especially:
- **quer3q** for Kraken Mount, AMPR EMU NG and Dump Forge,
- **ItsBlurf** for BFpilot, the model for the browser over the whole TV, and **owendswang** for the idea,
- **drakmor** for ShadowMountPlus,
- **BlackBearReloaded** for the ProsperoStore and ps5-homebrew-ui, on which the fullscreen app is built,
- **itsPLK** for the Payload Manager,
- **PSBrew** for MkPFS,
- **abcde6543** for PS5-NTFS-BROWSER,
- **John Törnblom** and the contributors of the PS5 payload SDK.

And to the testers who report bugs, send their logs and try test builds.

**Full Changelog**: https://github.com/strongt1me/ps5-cooling-system-center-pro/compare/v2.15.0...v2.15.1
