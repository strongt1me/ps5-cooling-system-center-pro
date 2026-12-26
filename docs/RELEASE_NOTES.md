# PS5 Cooling & System Center – Pro v2.17.5

## Highlights
- **PS4 games with unsigned program files start after converting:** the app now signs these files itself when it builds a PS4 package or an image.
- **Kraken Mount 0.6.3** and **LZ4 1.12.0** are built in.

## Fixes
- **Converting PS4 games:** some PS4 dumps contain plain, unsigned program files. They used to go into the PS4 package and the images as they were, and the game ended at the start with CE-100008-9. They are now fake-signed, as with PS5 games, including the older file type `0xFE00`. The window names the files before you start, and the game folder stays as it is.
- **Copies inside a dump are left alone:** a signed dump keeps the unsigned originals in the folder `decrypted`. Converting and packing no longer report or sign these copies, and they do not go into the PS4 package.

## Improvements
- **Kraken Mount 0.6.3 (quer3q):** when a game has a backport folder with a `fakelib`, its files now apply together with those in the game's own `fakelib`; with the same name, the backport folder wins. Before, only the backport folder counted. It also sets missing execute rights on program files itself.
- **"APR-EMU in the game" window:** for games that Kraken Mount plays itself, it now names Kraken Mount's own AMPR EMU NG, which it puts in at the start.
- **LZ4 1.12.0:** packing at level 9 is about a quarter faster (measured on a PC), and the packs stay practically the same size. Existing packs can still be read and unpacked.

## Notes
- **Updating:** "Update now" in the app is enough (from v2.8.0 on). Otherwise send the new ELF to port 9021 and copy the tiles FAKE86921 and FAKE86922 from this release again (the fullscreen app must be closed for that), then reload an open web page once.
- **Kraken Mount:** a running Kraken Mount stays on its old version when the app is updated. Stop it in the app and start it again, then 0.6.3 runs.
- **Tried on a PS5 Slim (firmware 12.00):** PS4 games with unsigned program files as an image and as a package, Kraken Mount 0.6.3, and a PS5 game packed, started and unpacked again with LZ4 1.12.0.
- **LZ4 packs and APR-EMU 0.4.2.1:** with the automatic selection a game can end right at the start with this version, with older packs as well. AMPR EMU NG, which the app puts in when a game has no matching APR-EMU yet, runs with the same packs.

## Downloads
| File | What it is for |
|---|---|
| `PS5_Cooling_System_Center_v2.17.5.elf` | The main program (send it to port 9021) |
| `FAKE86921.zip` | Fullscreen tile: copy the folder to `/data/homebrew/` |
| `FAKE86922.zip` | Browser tile: copy the folder to `/data/homebrew/` |
| `LIESMICH.txt` | Instructions (German) |
| `payload-manager.json` | List for itsPLK's Payload Manager: enter `https://github.com/strongt1me/ps5-cooling-system-center-pro/releases/latest/download/payload-manager.json` as the source, and it downloads the app from GitHub (with a SHA-256 check) |

## Thanks
To everyone whose work is in the app or makes it possible – the full list is in the app under "Credits" or Profile → Thanks. For this version especially [quer3q](https://github.com/quer3q) for Kraken Mount 0.6.3 and Dump Forge, and [Yann Collet](https://github.com/Cyan4973) for LZ4 1.12.0.

And to the testers who report bugs, send their logs and try test builds.

**Full Changelog**: https://github.com/strongt1me/ps5-cooling-system-center-pro/compare/v2.17.4...v2.17.5
