# PS5 Cooling & System Center – Pro v2.17.3

## Highlights
- **Dumps of PS4 games: two bugs with trophy files fixed.** A package that another program built from such a dump could fail to start ("The data is corrupted").

## Fixes
- **PS4 games with several trophy lists:** the dump always added a file `trophy00.trp`, also when the game has its own files from `trophy01.trp` on. That is one file too many. Now it is added only if the game has no trophy file of its own.
- **Encrypted files from PS4 packages:** the dump also wrote entries that are encrypted inside the package and that nobody can read as a file. When a game was dumped together with its update, an unreadable trophy file of the update could replace the readable one of the game. Such entries are now left out, and the dump's log names them.

## Notes
- **Updating:** "Update now" in the app is enough (from v2.8.0 on). Otherwise send the new ELF to port 9021 and copy the tiles FAKE86921 and FAKE86922 from this release again (the fullscreen app must be closed for that), then reload an open web page once.
- **Who is affected:** only dumps of PS4 games. The Dump Forge inside the app already left the extra trophy file out when it built a package. If a package that another program built from an older dump does not start, dump the game again.
- **Tried on a PS5 Slim (firmware 12.00):** a PS4 game dumped together with its update. The three encrypted entries were left out, and the trophy file, `npbind.dat`, `nptitle.dat` and `param.sfo` in the dump were readable.
- **Only checked on the PC:** games with several trophy lists, and updates with an encrypted trophy file. Neither was installed on the console.

## Downloads
| File | What it is for |
|---|---|
| `PS5_Cooling_System_Center_v2.17.3.elf` | The main program (send it to port 9021) |
| `FAKE86921.zip` | Fullscreen tile: copy the folder to `/data/homebrew/` |
| `FAKE86922.zip` | Browser tile: copy the folder to `/data/homebrew/` |
| `LIESMICH.txt` | Instructions (German) |
| `payload-manager.json` | List for itsPLK's Payload Manager: enter `https://github.com/strongt1me/ps5-cooling-system-center-pro/releases/latest/download/payload-manager.json` as the source, and it downloads the app from GitHub (with a SHA-256 check) |

## Thanks
To everyone whose work is in the app or makes it possible – the full list is in the app under "Credits" or Profile → Thanks. For this version especially **phantomptr** (ps5upload) and **Casaca87**, who found and described both causes.

And to the testers who report bugs, send their logs and try test builds.

**Full Changelog**: https://github.com/strongt1me/ps5-cooling-system-center-pro/compare/v2.17.2...v2.17.3
