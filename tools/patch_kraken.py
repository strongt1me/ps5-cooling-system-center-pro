#!/usr/bin/env python3
"""Makes Kraken Mount v0.2.0 and later not wait for ShadowMountPlus, v0.3.2 and later not offer its own update, v0.4.1 and later keep
off ShadowMountPlus's API port, v0.4.3 and later leave the fan to this app and keep their settings apart from a copy sent by hand, v0.6.0 and later
leave NTFS drives to the app's file manager (PS5 Cooling & System Center - Pro).

usage: patch_kraken.py <kraken-mount.elf> <out.elf>

1. Since v0.2.0 Kraken Mount waits at start (src/main.rs wait_ready) until kstuff is loaded AND no process named "shadowmountplus.elf" runs,
   and mounts nothing before. This app runs next to ShadowMountPlus on purpose (separate search folders, see KrakenMount in the manual), as it
   did with v0.0.1-beta. The name of the process is a string constant of 19 bytes in the program; its last byte is changed
   ("shadowmountplus.elf" -> "shadowmountplus.elX"), so that no process has that name and the wait for ShadowMountPlus ends at once. The
   wait for kstuff stays.
2. Since v0.3.2 Kraken Mount asks GitHub at every start for a newer release of itself (src/update.rs RELEASE_URL) and its own page then
   offers "Update", which downloads the release ELF and sends it to the loader. That copy is not changed as in 1: it takes the port over
   from this one and then waits for ShadowMountPlus, so nothing mounts while ShadowMountPlus runs. The first byte of that one URL is
   changed ("https://..." -> "xttps://..."): the console's HTTP library refuses the unknown scheme at once (no request leaves the console),
   no newer release is found, the page offers no update. A newer version comes with an update of the app (until 27.12.2026 also through a
   button of the app, which made the same changes in src/kraken.c). The ampr-emu-ng update of Kraken Mount has a URL of its own and is not touched.
3. Since v0.4.1 Kraken Mount also answers ShadowMountPlus's API on 127.0.0.1:10101 (src/web.rs serve_smp, for apps that only know
   ShadowMountPlus). ShadowMountPlus binds 0.0.0.0:10101; Rust binds with SO_REUSEADDR, and the BSD kernel lets a socket bound to the more
   precise 127.0.0.1 take every connection to 127.0.0.1:10101 - the way this app talks to ShadowMountPlus (src/smp.c: game list, eject,
   mount, move). With both running side by side, as here, ShadowMountPlus would no longer be reached. The port of that one listener is a
   16-bit immediate in the program, stored into the address on the stack right before the bind ("movw $0x2775, <d>(%rsp)",
   66 C7 44 24 <d> 75 27, found once per stage; <d> was 0x70 up to v0.4.3 and is 0x60 in v0.4.4, so any 8-bit offset is taken); it is
   changed to 18097 (0x46B1), a port nothing else uses: the listener stays, on a port no client asks. Kraken Mount's own API on 8097 is
   untouched. Its log still names 10101 (the log takes the number from other places, which are left alone). A version that has the listener
   (its log text "ShadowMount+ API on") but not this instruction stops the build: it must not go out taking ShadowMountPlus's connections.
4. Since v0.4.3 Kraken Mount has a Fan tab (src/fan.rs, off by default: fan_on = false): it writes the fan target temperature of
   /dev/icc_fan (byte 5 of the 28-byte block) and, with fan_reapply, writes it again every 15 s when the read-back differs. This app
   regulates that same byte (src/fan.c: it reads back every 2 s and takes the value back when something else moved it), so with the tab on
   both would write in turn and the fan would follow neither. The name of the device is a string constant of 12 bytes ("/dev/icc_fan",
   the constant DEVICE); its last byte is changed ("/dev/icc_fan" -> "/dev/icc_faX"): no such device exists, its open fails, Kraken Mount
   never reads or writes the fan and logs the error. The same text inside the description of fan_on (its config.toml comment) changes
   with it. Only the app's fan settings apply.
5. Kraken Mount reads its settings from /data/krakenmount/config.toml (one text constant, found once per stage). The app writes its own search folders there (Kraken-Games, and ShadowMountPlus's folders only while no ShadowMountPlus runs). A
   Kraken Mount that someone sends on their own reads that same file and so searched only Kraken-Games: the app's tiles FAKE86921/FAKE86922
   in /data/homebrew were never mounted and could not start the app (user, 12.12.2026). The name of the file is changed
   ("config.toml" -> "appcfg.toml", same length): the app's copy keeps its settings in a file of its own, a copy sent by hand keeps
   config.toml, which the app gives the full list (src/kraken.c split_config). A version without that text stops the build: it would share
   the file again.
6. Since v0.6.0 Kraken Mount looks every 5 s for NTFS drives on /dev/da* that back no mounted file system and mounts them writable with its
   own driver (NTFS-3G, src/netfs/ntfs.rs). This app's file manager does the same with its own driver (src/ntfsvol.c). Two drivers writing
   one volume, each with its own picture of it in memory, can break the file system on the stick (user, 19.12.2026: Kraken Mount's NTFS off,
   the app's stays). Kraken Mount knows an NTFS boot sector by the 8 bytes "NTFS    " at offset 3 (vendor/ntfs-browser part.c part_is_ntfs
   and its MBR check, NTFS-3G ntfs_boot_sector_is_ntfs); the compiler puts them into the program as the immediate of a movabs (48 B8 "NTFS    "),
   three times per stage. The last byte is changed ("NTFS    " -> "NTFS   X"): no boot sector matches, Kraken Mount finds no NTFS volume and
   never opens one for writing (it reads the partition table of an unmounted disk once, as before). Its network storages stay. A version
   with NTFS support ("ntfs://") where that text is not found stops the build.

Nothing else of the program changes (same length, same layout). The program carries itself twice (stage 2 with stage 1 inside, for its
self copy), so each text is found twice. Kraken Mount is GPL-3.0-or-later (quer3q); this is a modified copy: see
third_party/kraken_mount/ORIGIN.md.
"""
import re
import sys

CHANGES = [
    (b"shadowmountplus.elf", b"shadowmountplus.elX", "process name of ShadowMountPlus (no wait for it)"),
    (b"https://api.github.com/repos/quer3q/kraken-mount/releases/latest",
     b"xttps://api.github.com/repos/quer3q/kraken-mount/releases/latest", "own update check (no update offered)"),
    (b"/dev/icc_fan", b"/dev/icc_faX", "fan device (its fan control off: the app regulates the fan)"),
    (b"/data/krakenmount/config.toml", b"/data/krakenmount/appcfg.toml", "settings file (the app's copy: appcfg.toml, a copy sent by hand: config.toml)"),
    (b"NTFS    ", b"NTFS   X", "NTFS detection (NTFS drives stay with the app's file manager)"),
]


# 3: "movw $0x2775, <d>(%rsp)" (66 C7 44 24 <d> 75 27): the port 10101 of the ShadowMountPlus API listener, any 8-bit stack offset
SMP_PORT_STORE = re.compile(rb"\x66\xc7\x44\x24([\x00-\xff])\x75\x27", re.DOTALL)


def patch_smp_port(data):
    """The listener for ShadowMountPlus's API on port 18097 instead of 10101: (data, places changed)."""
    return SMP_PORT_STORE.subn(lambda m: b"\x66\xc7\x44\x24" + m.group(1) + b"\xb1\x46", data)


def main():
    src, dst = sys.argv[1], sys.argv[2]
    data = open(src, "rb").read()
    data, n = patch_smp_port(data)
    print("patch_kraken: ShadowMountPlus API port 10101 -> 18097 (keeps off ShadowMountPlus): %d place(s) changed in %s" % (n, src))
    if n == 0 and b"ShadowMount+ API on" in data:
        sys.exit("patch_kraken: %s answers ShadowMountPlus's API but its port store was not found: look at how this version binds 10101" % src)
    for old, new, what in CHANGES:
        assert len(old) == len(new)
        n = data.count(old)
        if n == 0:
            # an upstream version without it: nothing to change
            print("patch_kraken: %s: not found in %s, unchanged" % (what, src))
        else:
            data = data.replace(old, new)
            print("patch_kraken: %s: %d place(s) changed in %s" % (what, n, src))
    # a Kraken Mount with its own fan control whose device name was not found: the build stops, it must not go out with the fan tab working
    # against the app's regulation (audit 30.11.2026)
    if b"fan_on" in data and b"/dev/icc_faX" not in data:
        sys.exit("patch_kraken: %s has a fan control (fan_on) but no /dev/icc_fan to switch off: look at how this version opens the fan" % src)
    # the app's copy must not read config.toml: a Kraken Mount sent by hand would lose homebrew and with it the app's tiles (12.12.2026)
    if b"/data/krakenmount/appcfg.toml" not in data:
        sys.exit("patch_kraken: %s has no /data/krakenmount/config.toml to rename: look at where this version keeps its settings" % src)
    # two NTFS drivers on one stick can break its file system: a Kraken Mount with NTFS support must not go out with it working (19.12.2026)
    if b"ntfs://" in data and b"NTFS   X" not in data:
        sys.exit("patch_kraken: %s mounts NTFS drives (ntfs://) but its NTFS boot sector check was not found: look at how this version knows NTFS" % src)
    # 0.6.4 and later closes its ports for rest mode and leaves its process number in rest.pid; the app reads that file and the name of the process to
    # tell a copy that rests from one that is switched off (src/kraken.c kr_resting, KR_REST_PID, KR_PROCESS). A version that says it another way
    # would be taken for "off" and get a second copy sent beside it (28.12.2026)
    for need, what in ((b"/data/krakenmount/rest.pid", "the file it writes while it rests (src/web.rs)"), (b"\0kraken-mount.elf\0", "the name of its process as a string of its own (ps5/entry.c)")):
        if need not in data:
            sys.exit("patch_kraken: %s has no %s, %s: src/kraken.c kr_resting relies on it, look at how this version rests" % (src, need.strip(b"\0").decode(), what))
    open(dst, "wb").write(data)


if __name__ == "__main__":
    main()
