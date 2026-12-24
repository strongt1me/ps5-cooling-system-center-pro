# PS5 Cooling & System Center – Pro v2.17.2

## Highlights
- **Network shares that require encryption can be opened now.** With some servers the file manager only said that the connection was lost.
- **Knows firmware 14.42.** Until now the app covered 1.00 to 14.40.

## Improvements
- **Firmware 14.42:** the app, its helper programs and the built-in Dump Forge are built with the newest start-up code of the PS5 payload SDK, which knows this firmware. On a firmware it does not know, a program does not start at all. Kraken Mount already knew 14.42. The start-up code also fixes three bugs of the SDK (two possible buffer overflows, and leftovers when libraries are closed).

## Fixes
- **Encrypted network shares (SMB) in the file manager:** if a share requires encryption, it could not be opened in two cases: when the server also requires signatures, and always with SMB 3.0 and 3.0.2. Shares without encryption were not affected.

## Notes
- **Updating:** "Update now" in the app is enough (from v2.8.0 on). Otherwise send the new ELF to port 9021 and copy the tiles FAKE86921 and FAKE86922 from this release again (the fullscreen app must be closed for that), then reload an open web page once.
- **Tried on a PS5 Slim (firmware 12.00):** an encrypted share of a Windows 11 PC that also requires signatures (SMB 3.1.1): opening it, reading folders and copying 311 files (167 MB); all copies were identical to the originals. When the share disappeared while copying, the job ended with a clear message and left no partial file behind.
- **Tried on a PS5 Slim and a PS5 Pro (firmware 12.00), with the new start-up code:** the app, starting and ending a PS5 game, and Dump Forge building a package. On the Pro also pausing a game in the background, on the Slim installing a package, starting the game from it and uninstalling it.
- **ShadowMountPlus 1.7beta14a, tried on the PS5 Slim after v2.17.1:** the `fakelib` of the game and the one in the backport folder count together, and the backport folder wins if both hold a file of the same name. The app shows it correctly.
- **Encrypted shares with SMB 3.0, 3.0.2 and 3.1.1, tried on the PS5 Slim against Samba**, the server most NAS devices use: a test program with the file manager's own code signed in, listed folders and copied files, every copy identical.
- **Decrypting while dumping still ends at firmware 14.23.** The address it needs on 14.40 and 14.42 is not known yet; the app leaves this step out there.
- **Not tried on a console:** a real NAS, and any firmware from 14.00 on, 14.42 included (on the PC the start-up code accepts it) – if you have one of them, a short report helps a lot.

## Downloads
| File | What it is for |
|---|---|
| `PS5_Cooling_System_Center_v2.17.2.elf` | The main program (send it to port 9021) |
| `FAKE86921.zip` | Fullscreen tile: copy the folder to `/data/homebrew/` |
| `FAKE86922.zip` | Browser tile: copy the folder to `/data/homebrew/` |
| `LIESMICH.txt` | Instructions (German) |
| `payload-manager.json` | List for itsPLK's Payload Manager: enter `https://github.com/strongt1me/ps5-cooling-system-center-pro/releases/latest/download/payload-manager.json` as the source, and it downloads the app from GitHub (with a SHA-256 check) |

## Thanks
To everyone whose work is in the app or makes it possible – the full list is in the app under "Credits" or Profile → Thanks. For this version especially **Ronnie Sahlberg** and the contributors of libsmb2, and the **Samba** team, whose server found the bugs, and **John Törnblom** and **EchoStretch** for the SDK.

And to the testers who report bugs, send their logs and try test builds.

**Full Changelog**: https://github.com/strongt1me/ps5-cooling-system-center-pro/compare/v2.17.1...v2.17.2
