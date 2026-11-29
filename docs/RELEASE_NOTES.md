# PS5 Cooling & System Center – Pro v2.0.0

## Highlights
- **Profile suggestions per game.** The app learns, game by game, how this console behaves – no model, plain statistics you can check. For every session in automatic mode it measures the time 1 °C or more above the target, the fan's jumps of 10 points or more, and the setting in force. After three sessions of at least 10 minutes it suggests **Cool** when the game spends 20 % of the time or more above the target (or the temperature warning came), otherwise **Quiet** when the fan jumps 20 times an hour or more. Each suggestion gives its reason from the measured values, with *Apply* (creates the game profile) and *Hide*. The app never switches by itself. Browser: Cooling → "Profiles per game"; fullscreen: Cooling → Settings → Game profiles.
- **See what a kept game profile does:** from two sessions with the profile, before → after (time above the target, fan jumps, typical peak, average fan speed), improvements in green.
- **Play time** names the time above the target and the fan jumps for every session of 5 minutes or more (web and fullscreen).

## What's new
- Removing a game profile now asks first (web and fullscreen), naming the game, the target and the mode.
- Names in Cyrillic, Greek, Polish/Czech or Japanese/Chinese/Korean get proper initials on game cards, packages and payload tiles.
- Quotation marks follow the language, also around game names: “…” in English, «…» in Russian, Spanish and Italian, « … » in French, ”…” in Swedish.
- Fullscreen app: the job card's line about the original is short and keeps the folder ("Original moved → /mnt/ext0/PS5-Sicherung/Spiele"); a refusal or failure keeps the app's full reason.
- Shorter Russian texts in the fullscreen app where they were cut off; two messages of the game switch are now translated in all languages.
- Light design of the web page: effect values, main buttons and muted text are readable.

## Fixes
- Sessions with a game profile would almost never have counted: at the switch into a game the play-time recorder often read the fan's snapshot from before (without the game profile) and took it for a change of setting. Found and fixed before this first release of the feature; 67 checks cover the evaluation.
- Web: "Remember current setting" stayed on the previous game after a game switch; on phones "Eject" in the file manager slid next to the wrong drive; the chart legend and the manual's tables scrolled the page sideways; "-1 °C" and "0 of 3 sessions" for missing values; "undefined" in a delete plan; 16 texts were not translated.
- Fullscreen: the live row of the play time read "Show all", the space key read "Empty", the serial number lacked its hint, and the settings now load game profiles and suggestions as soon as they open.
- API: `GET /api/v1/library/orig/check` quietly checked a shortened path when the destination was too long; it is refused now, as with POST.

## Notes
- **On the console:** the Slim and the Pro run this state (sent and checked by SHA-256); the suggestions answer there. Suggestions themselves need real game sessions first – three sessions of at least 10 minutes per game.
- **Tested on the PC:** 48 host tests with the fan simulation, 401 tests of the fullscreen app, fuzzing of the session file and the evaluation without a finding, and a check of the ELF and both tiles for anything private.
- The thresholds (3 sessions, 10 minutes, 20 % above the target, 20 jumps an hour) are starting values.
- An older version of the app skips the new session lines in its play-time view only; nothing is lost.
- Send the new ELF to port 9021 and copy the tiles FAKE86921 and FAKE86922 from this release again (the fullscreen app must be closed for that). After that, reload an open web page once.

## Downloads
| File | What it is for |
|---|---|
| `PS5_Cooling_System_Center_v2.0.0.elf` | The main program (send it to port 9021) |
| `FAKE86921.zip` | Fullscreen tile: copy the folder to `/data/homebrew/` |
| `FAKE86922.zip` | Browser tile: copy the folder to `/data/homebrew/` |
| `LIESMICH.txt` | Instructions (German) |
| `payload-manager.json` | List for itsPLK's Payload Manager: enter `https://github.com/strongt1me/ps5-cooling-system-center-pro/releases/latest/download/payload-manager.json` as the source, and it downloads the app from GitHub (with a SHA-256 check) |

## Thanks
To everyone whose work is in the app or makes it possible – the full list is in the app under "Credits" or Profile → Thanks. Especially **quer3q** for Kraken Mount, Dump Forge and AMPR EMU NG, **drakmor** for ShadowMountPlus, **abcde6543** for PS5-NTFS-BROWSER, **gasb07** for PS4Mount, **itsPLK** for the Payload Manager and the payload mirror, and **John Törnblom** and the contributors of the PS5 payload SDK.

**Full Changelog**: https://github.com/strongt1me/ps5-cooling-system-center-pro/compare/v1.99.0...v2.0.0
