# PS5 Cooling & System Center – Pro v2.6.0

## Highlights
- **AMPR EMU (NG) and the AMPR index go straight into the image:** For `.ffpkg` and `.ffpfs` the app now writes the APR-EMU/PlayGo file and the AMPR index into the image file itself. No backport folder is needed any more. ShadowMountPlus only mounts these images read-only, so before this the files could only go into a backport folder.
- **The index is built right after installing:** Installing AMPR EMU or AMPR EMU NG rebuilds the AMPR index in the same job.
- **Images that could not be handled before:** `.ffpfsc`, full `.exfat` images and read-only images get the index in the backport folder beside the image, instead of an error.
- **Bundled components updated:** AMPR EMU NG 0.5.2 and Dump Forge 0.6.2.
- **Nothing about ejecting a drive has changed.**

## New
### Writing directly into images (`.ffpkg`, `.ffpfs`)
- The app writes into the image the way "Edit image" in the PC program PS5 Dump & Image Converter does.
- If ShadowMountPlus has the image mounted, the app unmounts it, writes and mounts it again.
- The old bytes of every changed spot are kept in `<image>.undo` until the job is done. An interrupted job is rolled back the next time the image is opened. The journal has the same format as the PC program's, so either program can roll back the other's.
- An `.ffpkg` never grows: only free blocks are used. An `.ffpfs` grows by the size of the new file.
- If writing directly is not possible (Kraken Mount holds the image, it is full, or its layout is unknown), the app falls back to the backport folder and says why in its message.
- `.exfat` and `.ffpfsc` keep the previous route.

### AMPR index in the backport folder
- The backport folder is `<search path>/backports/<title ID>`; ShadowMountPlus lays it over the image when the game starts.
- If an index already lies there, it is renewed there. Files of the backport folder (for example `fakelib/libSceAmpr.sprx`) are included in the index.
- Browser and fullscreen app show where the index lies ("In the image" / "Backport folder").
- If the APR-EMU file has to go into the backport folder and that folder has no `fakelib` yet, the app copies along the rest of the game's `fakelib`. The folder then replaces the image's one completely.

### Index right after installing
- The rebuilt index covers the game folder and all images.
- If the index cannot be built (for example for games in LZ4/zstd packs), the file stays installed and the message names the reason.
- Fullscreen app: the line "Installed · AMPR index rebuilt (N files)".

## Improvements
- **`.ffpfs` readable:** The app read `.ffpfs` (a PFS image as MkPFS `pack folder --raw` builds it) like an `.ffpfsc` and refused it. APR-EMU, "Check image" and "Unpack to a folder" now work with it.
- **Mounting after unmounting:** For a few seconds after an unmount, ShadowMountPlus answers a new mount with "Input/output error". The app now tries up to seven times, 5 seconds apart (three times before).

## Bundled components
- **AMPR EMU NG 0.5.2** (quer3q): 0.5.2 and 0.5.1 are bundled, each with and without log; 0.5.0 is removed. According to its release, 0.5.2 fixes save problems and a user-settings error in Marvel's Wolverine without packs (#116): the runtime keeps fewer open files for itself. The index calculator still applies to 0.5.2.
- **Dump Forge 0.6.2** (quer3q):
  - DLC with licence only is built correctly by 0.6.2 itself for games with an icon (#86). The app now uses its helper folder only for Dump Forge 0.6.1 or older.
  - A built FPKG has as many PlayGo chunks as the game (#87).
  - Dump Forge answers again after rest mode (#85).

## Notes
- **Eject:** Ejecting and the eject buttons are unchanged. Every new access to a drive goes through the drive gate and the job register, like the existing ones.
- **Tried on the Slim (firmware 12.00):**
  - A test copy of a game (1.7 GB) as `.ffpkg`, both free and mounted by ShadowMountPlus, and as `.ffpfs`: install, remove and "Check image".
  - ShadowMountPlus read back exactly the written file and index (SHA-256 compared), and the `.ffpfs` started as a game.
  - Gear.Club Unlimited 2 (`.ffpkg`, 27.7 GB on USB): AMPR EMU NG 0.5.2 and the index (9,364 files) were written into the image in 19 seconds, without a backport folder. The game starts and AMPR EMU NG 0.5.2 shows its message on the console.
- **On the PC** the image editor ran against six self-built images (64K/32K/16K blocks and PFS) with 163 checks, including interruptions at four points. The results were checked with the PC program and MkPFS.
- **Not yet tried on a console:** a Dump Forge 0.6.2 job.
- **Back up the image first.** For a game you care about, keep a copy of the image before installing. The `.undo` journal only covers an interrupted job, not a finished one.
- Send the new ELF to port 9021 and copy the tiles FAKE86921 and FAKE86922 from this release again (the fullscreen app must be closed for that). After that, reload an open web page once.

## Downloads
| File | What it is for |
|---|---|
| `PS5_Cooling_System_Center_v2.6.0.elf` | The main program (send it to port 9021) |
| `FAKE86921.zip` | Fullscreen tile: copy the folder to `/data/homebrew/` |
| `FAKE86922.zip` | Browser tile: copy the folder to `/data/homebrew/` |
| `LIESMICH.txt` | Instructions (German) |
| `payload-manager.json` | List for itsPLK's Payload Manager: enter `https://github.com/strongt1me/ps5-cooling-system-center-pro/releases/latest/download/payload-manager.json` as the source, and it downloads the app from GitHub (with a SHA-256 check) |

## Thanks
To everyone whose work is in the app or makes it possible – the full list is in the app under "Credits" or Profile → Thanks. Especially:
- **drakmor** for ShadowMountPlus, through which the app ejects USB drives,
- **quer3q** for Kraken Mount, Dump Forge and AMPR EMU NG,
- **PSBrew** for MkPFS,
- **abcde6543** for PS5-NTFS-BROWSER,
- **gasb07** for PS4Mount,
- **itsPLK** for the Payload Manager,
- **John Törnblom** and the contributors of the PS5 payload SDK.

And to the testers who report bugs, send their logs and try test builds.

**Full Changelog**: https://github.com/strongt1me/ps5-cooling-system-center-pro/compare/v2.5.4...v2.6.0
