#!/usr/bin/env python3
"""Can the start-up code of this SDK (or of this ELF) initialise a given firmware?

Every payload starts in the SDK's crt1.o. Before main() runs, its
__kernel_init() reads the console's firmware version and compares it with the
versions it has kernel offsets for, one case after the other:

    cmpl $0x13600000, %r14d        ; 13.60

A firmware that has no case there makes the start fail before main(), with no
line in any log. SDK v0.41 stops at 13.40; the case for 13.60 came with v0.42,
14.00 and 14.10 with v0.45, 14.20 and 14.22 with v0.50 (every firmware from 1.00 to
14.22), 14.23 and 14.40 with v0.52, 14.42 with the start-up code of 23.12.2026
(ps5-payload-dev/sdk, commit dfcd88c5), which this project is built with.

This script looks for those comparisons in the machine code:

    check_sdk_firmware.py sdk <PS5_PAYLOAD_SDK> [firmware ...]
        the SDK's target/lib/crt1.o: is it new enough to build with?
    check_sdk_firmware.py elf <file.elf> [firmware ...]
        a finished ELF: the CRT is linked into it, so this is what the console
        will run (used after the build, and before a release)

Firmware is written the way people say it: 13.60. A version is found when its
value (BCD, major and minor in the top half: 13.60 is 0x13600000) occurs as the
operand of a compare instruction. In a finished ELF or eboot.bin only its own
executable segments are searched: the files packed into it (the app inside a
tile, Kraken Mount inside the app) have start-up code of their own, which says
nothing about this one. A value that occurs only as other bytes is missing.
Until 23.12.2026 such a value counted as found with a notice: 14.40
(0x14400000) turns up by chance in almost every file, so an ELF built with
v0.50, which does not know it, passed. Should a future compiler lay the switch
out differently, this check fails and has to be taught the new form.

Exit status: 0 all found, 1 something missing or unreadable, 2 wrong usage.

Written for this project (03.10.2026). The idea of checking the CRT for the
13.60 case, and the SDK version that has it, come from PS5 Game Compressor's
build, which does the same with a single byte pattern.
"""

import pathlib
import struct
import sys


def bcd_word(text):
    """'13.60' -> 0x13600000."""
    major, minor = text.split(".")
    if len(major) != 2 or len(minor) != 2:
        raise ValueError(text)
    return (int(major, 16) << 24) | (int(minor, 16) << 16)


def executable_parts(data):
    """[(start, end), ...] of the executable segments in the file, of an ELF or a signed eboot.bin; None when it is neither."""
    base, moved = 0, {}
    if data[:4] == b"\x4f\x15\x3d\x1d":          # signed: a table of parts first, then the ELF header; each part names its segment
        count = struct.unpack_from("<H", data, 0x18)[0]
        for i in range(count):
            props, offset, size, _ = struct.unpack_from("<4Q", data, 0x20 + i * 0x20)
            if props & 0x800:                       # the segment itself, not its digests
                moved[(props >> 20) & 0xFFF] = (offset, offset + size)
        base = 0x20 + count * 0x20
    if data[base:base + 5] != b"\x7fELF\x02":
        return None
    phoff = struct.unpack_from("<Q", data, base + 0x20)[0]
    phentsize, phnum = struct.unpack_from("<2H", data, base + 0x36)
    parts = []
    for i in range(phnum):
        kind, flags, offset, _, _, size = struct.unpack_from("<2I4Q", data, base + phoff + i * phentsize)
        if kind == 1 and flags & 1 and size:        # PT_LOAD, PF_X
            part = (offset, offset + size) if not base else moved.get(i)
            if part:
                parts.append(part)
    return parts


def find(data, word, parts):
    """The offset of a compare instruction against word inside one of the parts, or None."""
    needle = struct.pack("<I", word)
    for start, end in parts:
        i = data.find(needle, start, end)
        while i != -1:
            # cmp eax, imm32            3D id
            # cmp r/m32 (reg), imm32    81 F8+r id  (REX.B before it for r8d-r15d)
            if i - 1 >= start and data[i - 1] == 0x3D:
                return i - 1
            if i - 2 >= start and data[i - 2] == 0x81 and 0xF8 <= data[i - 1] <= 0xFF:
                return i - 2
            i = data.find(needle, i + 1, end)
    return None


def main(argv):
    if len(argv) < 3 or argv[1] not in ("sdk", "elf"):
        print(__doc__.split("\n\n")[0], file=sys.stderr)
        print("usage: check_sdk_firmware.py sdk <PS5_PAYLOAD_SDK> [firmware ...]\n"
              "       check_sdk_firmware.py elf <file.elf> [firmware ...]", file=sys.stderr)
        return 2

    mode, target, wanted = argv[1], pathlib.Path(argv[2]), argv[3:]
    path = target / "target" / "lib" / "crt1.o" if mode == "sdk" else target
    try:
        data = path.read_bytes()
        words = [(fw, bcd_word(fw)) for fw in wanted]
    except OSError as exc:
        print(f"Cannot read {path}: {exc}", file=sys.stderr)
        return 1
    except ValueError as exc:
        print(f"Not a firmware version like 13.60: {exc}", file=sys.stderr)
        return 2

    parts = [(0, len(data))]                        # crt1.o is a small object file without segments
    if mode == "elf":
        try:
            parts = executable_parts(data)
        except struct.error:
            parts = None
        if not parts:
            print(f"{path}: no ELF or eboot.bin with executable segments", file=sys.stderr)
            return 1

    missing = []
    for fw, word in words:
        at = find(data, word, parts)
        if at is not None:
            print(f"  {fw}: found, compared at file offset 0x{at:x}")
        else:
            print(f"  {fw}: MISSING")
            missing.append(fw)
    sys.stdout.flush()

    if missing:
        what = "This SDK's CRT" if mode == "sdk" else "This ELF"
        print(f"{what} has no case for firmware {', '.join(missing)}: a console on that "
              "firmware would not get past the start-up code, and nothing would be logged.\n"
              "Build with ps5-payload-sdk v0.52 plus the start-up code of 23.12.2026, or newer (docs/ENTWICKLUNG.md says how to get it), "
              "or name the firmware you need with FW_NEED=... when you build for older ones.",
              file=sys.stderr)
        return 1
    if wanted:
        print(f"{path.name}: start-up code covers firmware {', '.join(wanted)}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main(sys.argv))
