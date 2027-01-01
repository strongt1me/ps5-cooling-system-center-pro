#!/usr/bin/env python3
"""Takes the name of the console maker out of Dump Forge's texts (PS5 Cooling & System Center - Pro: no vendor name in any text of the program).

usage: patch_dumpforge.py <ps5-dump-forge.elf> <out.elf>
       patch_dumpforge.py --check <ps5-dump-forge.elf>

Dump Forge 0.6.1 names the maker in its "Restore metadata online" texts (0.6.2 also in its Workbench "Restore metadata" and the note of the level Smallest, and in two names of its code) (the metadata of a game comes from the official update server): in the
dictionaries of its web page and in its command line help and messages. Only these places are changed, the length of the file stays the same:

1. The web page ships one gzip dictionary per language (12 languages since 0.7.1). Each is unpacked, the phrase is replaced by "official" in the language
   ("von Sonys Update-Server" -> "vom offiziellen Update-Server"), packed again with zopfli and padded to exactly the old length with the FNAME
   field of the gzip header (RFC 1952: a name of any length, ignored by every reader), so that no offset in the file moves. Needs the python
   module zopfli (pip install zopfli); the repacked stream must not be longer than the old one.
2. Texts of the command line help and of the messages are length-prefixed or pooled strings of the Rust program: each is replaced by a
   text of the same length ("Sony's" -> "online" and the like; the table PLAIN).
3. The program carries a compressed copy of itself (a zstd frame of 14 MB, level 22, which it writes to /data/dumpforge/ps5-dump-forge.elf for
   the home-screen tile). That copy holds the same dictionaries and strings, so it is unpacked, changed like the program (1 and 2), packed again
   with zstd at the same level (that gives the old length for the old content; a shorter result is padded with a skippable zstd frame, which
   every decoder skips) and put back. In front of the frame is a small header ("PDFGSELF", the unpacked and the packed size, then the SHA-256 of
   the unpacked copy, 32 bytes): Dump Forge compares the unpacked copy with that value and refuses a copy that does not match ("self copy ...:
   failed: SHA-256 mismatch", found at the second start on 03.12.2026), so the value is renewed for the changed copy (the sizes stay the same).
   Needs the python module zstandard (pip install zstandard).
   Why not leave it: its dictionaries are stored as raw blocks of that frame (zstd copies data it cannot shrink), with a 3 byte block header
   every 128 KB in between. The gzip streams in there look like a second, "damaged" copy of the dictionaries (CRC wrong, nothing points at it);
   patching them in place breaks the frame (the first version of this tool did: "self copy ... failed: decompressing: Destination buffer is too
   small" in the log of Dump Forge, found at the first start on the console on 03.12.2026).

Not changed: the certificate name in the DER trust anchor ("Sony Computer Entertainment Inc." inside the root certificate the program
checks the official update server against): it is not text, a change would break the certificate check. --check lists every place where the
word is left (in the program and in its compressed copy) and exits with 1 when one is not that certificate.

Dump Forge is GPL-3.0-or-later (quer3q); the result is a modified copy: see third_party/dump_forge/ORIGIN.md. A newer Dump Forge needs its texts
looked at again: a dictionary with a phrase not in RULES stops the run with the text in question.
"""
import functools
import hashlib
import re
import struct
import sys
import zlib

# the DER trust anchor: PrintableString of 32 bytes (tag 0x13, length 0x20 = a space), the only place where the word may stay
CERT = b"\x13 Sony Computer Entertainment Inc."

# gzip dictionaries: language -> (old, new) in the order they are tried (longer phrases first; a leading space goes with the word when the
# new text is not Latin: CJK is not set with spaces)
RULES = {
    "en": [("from Sony's update server", "from the official update server"),
           ("Puts Sony's metadata", "Puts the official metadata"),
           ("Apply Sony's metadata?", "Apply the official metadata?"),
           ("Sony's metadata", "The official metadata"),
           # 0.6.2: Workbench "Restore metadata" and the note of the level Smallest
           ("Closest to Sony's level 7.", "Closest to the official level 7."),
           ("from Sony's server", "from the official server"),
           ("The game's files and Sony's", "The game's files and the official ones"),
           ("Sony's files for this version", "The official files for this version"),
           ("On Sony's server", "On the official server"),
           ("Downloads Sony's sce_sys files", "Downloads the official sce_sys files"),
           ("The game's files match Sony's:", "The game's files match the official ones:"),
           ("Compare with Sony's files", "Compare with the official files")],
    "de": [("von Sonys Update-Server", "vom offiziellen Update-Server"),
           ("Legt Sonys Metadaten", "Legt die offiziellen Metadaten"),
           ("Sonys Metadaten anwenden?", "Die offiziellen Metadaten anwenden?"),
           ("Sonys Metadaten", "Die offiziellen Metadaten"),
           ("Am nächsten an Sonys Stufe 7.", "Am nächsten an der offiziellen Stufe 7."),
           ("vom Server von Sony", "vom offiziellen Server"),
           ("Die Dateien des Spiels und die von Sony", "Die Dateien des Spiels und die offiziellen"),
           ("Die Dateien von Sony für diese Version", "Die offiziellen Dateien für diese Version"),
           ("Auf dem Server von Sony", "Auf dem offiziellen Server"),
           ("Lädt die sce_sys-Dateien von Sony für", "Lädt die offiziellen sce_sys-Dateien für"),
           ("stimmen mit denen von Sony überein", "stimmen mit den offiziellen überein"),
           ("Mit den Dateien von Sony vergleichen", "Mit den offiziellen Dateien vergleichen"),
           ("Die Metadaten von Sony", "Die offiziellen Metadaten")],                           # 0.7.0: ps4Note
    "es": [("servidor de actualizaciones de Sony", "servidor oficial de actualizaciones"),
           ("metadatos de Sony", "metadatos oficiales"),
           ("nivel 7 de Sony", "nivel 7 oficial"),
           ("servidor de Sony", "servidor oficial"),
           ("archivos de Sony", "archivos oficiales"),
           ("sce_sys de Sony", "sce_sys oficiales"),
           ("los de Sony", "los oficiales")],
    "fr": [("serveur de mises à jour de Sony", "serveur officiel de mises à jour"),
           ("métadonnées de Sony", "métadonnées officielles"),
           ("niveau 7 de Sony", "niveau 7 officiel"),
           ("serveur de Sony", "serveur officiel"),
           ("fichiers de Sony", "fichiers officiels"),
           ("sce_sys de Sony", "sce_sys officiels"),
           ("et ceux de Sony", "et les officiels"),
           ("à ceux de Sony", "aux officiels")],
    "it": [("server degli aggiornamenti di Sony", "server ufficiale degli aggiornamenti"),
           ("metadati di Sony", "metadati ufficiali"),
           ("livello 7 di Sony", "livello 7 ufficiale"),
           ("server di Sony", "server ufficiale"),
           ("file di Sony", "file ufficiali"),
           ("sce_sys di Sony", "sce_sys ufficiali"),
           ("quelli di Sony", "quelli ufficiali")],
    "pt": [("servidor de atualizações da Sony", "servidor oficial de atualizações"),
           ("metadados da Sony", "metadados oficiais"),
           ("nível 7 da Sony", "nível 7 oficial"),
           ("servidor da Sony", "servidor oficial"),
           ("arquivos da Sony", "arquivos oficiais"),
           ("sce_sys da Sony", "sce_sys oficiais"),
           ("os da Sony", "os oficiais")],
    "ru": [("с сервера обновлений Sony", "с официального сервера обновлений"),
           ("сервера обновлений Sony", "официального сервера обновлений"),
           ("Метаданные Sony", "Официальные метаданные"),
           ("метаданные Sony", "официальные метаданные"),
           ("к уровню 7 у Sony", "к официальному уровню 7"),
           ("с сервера Sony", "с официального сервера"),
           ("На сервере Sony", "На официальном сервере"),
           ("Файлы игры и файлы Sony", "Файлы игры и официальные файлы"),
           ("Файлы Sony для этой версии", "Официальные файлы для этой версии"),
           ("файлы sce_sys Sony", "официальные файлы sce_sys"),
           ("с файлами Sony", "с официальными файлами")],
    "ja": [(" Sony のアップデートサーバー", "公式のアップデートサーバー"),
           ("Sony のアップデートサーバー", "公式のアップデートサーバー"),
           (" Sony のメタデータ", "公式のメタデータ"),
           ("Sony のメタデータ", "公式のメタデータ"),
           (" Sony の", "公式の"),
           ("Sony の", "公式の")],
    "ko": [("Sony 업데이트 서버", "공식 업데이트 서버"),
           ("Sony 메타데이터", "공식 메타데이터"),
           ("Sony의 ", "공식 "),
           ("Sony ", "공식 ")],
    "zh": [(" Sony 的更新服务器", "官方更新服务器"),
           ("Sony 的更新服务器", "官方更新服务器"),
           (" Sony 的元数据", "官方元数据"),
           ("Sony 的元数据", "官方元数据"),
           (" Sony 元数据", "官方元数据"),
           ("Sony 元数据", "官方元数据"),
           (" Sony ", "官方"),
           ("Sony ", "官方")],
    # the page calls ${a(`Sony`)} (a helper that sets the name): "the update server of Sony" -> "the official update server",
    # "the metadata from Sony" -> "the official metadata"
    "ar": [("بيانات Sony الوصفية", "البيانات الوصفية الرسمية"),                             # 0.7.0: ps4Note ("Sony's metadata is for PS5 games only")
           ("خادم تحديثات ${a(`Sony`)}", "خادم التحديثات الرسمي"),
           ("من ${a(`Sony`)}", "الرسمية"),
           ("المستوى 7 في ${a(`Sony`)}", "المستوى الرسمي 7"),
           ("خادم Sony", "الخادم الرسمي"),
           ("ملفات Sony", "الملفات الرسمية"),
           ("من Sony", "الرسمية")],
    # 0.7.1: Persian. "downloads ... from Sony" -> "from the official server", else the name follows what it belongs to, as the adjective does
    "fa": [("از ${a(`Sony`)} دانلود", "از سرور رسمی دانلود"),
           ("${a(`Sony`)}", "رسمی")],
}

# names in the code of the page and in its dictionaries, renamed in every gzip stream before RULES (0.6.2: the dictionary key onSony and the
# field sony of a metadata file, which the program names in its JSON: see "\x00sony\x00" in PLAIN; the same length is not needed here)
IDENTS = [(re.compile(r"\bonSony\b"), "onSrvr"), (re.compile(r"\.sony\b"), ".srvr")]

# strings of the program (command line help, messages): the same length, the text in front of and behind is kept
PLAIN = [
    (", so Sony's can't be matched to it", ", so the XML can't be mapped to it"),
    ("metadata: the output gets Sony's ", "metadata: the output gets online "),
    ("gets Sony's metadata for this version", "gets online metadata for this version"),
    ("from Sony's update server, as one edit with any other\n", "from the official server, as one edit with any other \n"),
    ("the output gets Sony's\n", "the output gets online\n"),
    ("take Sony's sdkVersion", "take online sdkVersion"),
    ("Sony's metadata goes into", "Online metadata goes into"),
    ("Sony's version XML offers ", "Online version XML offers "),
    ("the game's files match Sony's", "the game's files are official"),
    ("the languages of Sony's playgo-chunk.dat", "the languages of online playgo-chunk.dat"),
    # 0.6.2
    ("metadata: Sony's copy differs in ", "metadata: online copy differs in "),
    ("closest to Sony's level 7", "closest to retail level 7"),
    ("\x00sony\x00", "\x00srvr\x00"),       # the name of the field of a metadata file in the JSON for the page (serde, a pooled string)
    # 0.7.0: a PS4 source refuses the metadata (core's metadata.rs), the help of the command line on a DLC's licence
    ("Sony's metadata is for PS5 games only", "online metadata is for PS5 games only"),
    ("licence as Sony's additional content", "licence as retail additional content"),
    # 0.7.4: what it says of a DLC that is a licence key alone (licence_only.rs, three messages)
    ("(Sony's tools refuse ", "(retail tools refuse "),
]

GZ_MAGIC = re.compile(rb"\x1f\x8b\x08[\x00\x08]\x00\x00\x00\x00\x02\xff")   # as Dump Forge writes it (and as this tool writes it back)
ZSTD_MAGIC = b"\x28\xb5\x2f\xfd"
SKIP_MAGIC = b"\x50\x2a\x4d\x18"                                              # skippable frame 0x184D2A50 (little endian)
ZSTD_SPAN = 16 * 1024 * 1024                                                  # more than any frame in the program (4.8 MB)
COPY_MIN = 1 << 20                                                            # a compressed copy of the program is an ELF of at least this size
# What a Dump Forge this tool knows is made of (review 22.12.2026): one compressed copy of itself, and at least this many dictionaries of the web page in
# the program and again in the copy (0.6.1: 11 languages, 0.7.1: 12). A build that packs them another way (another gzip header, a frame over 16 MB) would
# hide the word from this tool, and it would call the file clean: fewer than this stops the run instead.
EXPECT_COPIES = 1
MIN_DICTS = 11
DICT_MARK = b"onSrvr"                                                         # the renamed key (IDENTS): in every dictionary this tool has changed


def dictionaries(buf, skip=()):
    """How many gzip streams of `buf` (outside `skip`) are dictionaries this tool has changed."""
    return sum(1 for _, _, raw, ok in streams(buf, skip) if ok and DICT_MARK in raw)


def layout_problems(buf):
    """Why `buf` is not a patched Dump Forge as this tool knows it: [text, ...], empty when it is."""
    copies = self_copies(buf)
    if len(copies) != EXPECT_COPIES:
        return ["%d compressed copies of the program found, not %d" % (len(copies), EXPECT_COPIES)]
    out = []
    n = dictionaries(buf, [(o, o + l) for o, l, _ in copies])
    if n < MIN_DICTS:
        out.append("only %d changed dictionaries found in the program, at least %d expected" % (n, MIN_DICTS))
    for o, _, inner in copies:
        n = dictionaries(inner)
        if n < MIN_DICTS:
            out.append("only %d changed dictionaries found in the compressed copy at %d, at least %d expected" % (n, o, MIN_DICTS))
    return out


def language(text):
    """Which dictionary this is, by the script most of it is written in (the Latin ones by a word of the metadata texts)."""
    def n(rx):
        return len(re.findall(rx, text))
    if n("[پچژگ]") > 300:                                       # letters of Persian that Arabic does not have
        return "fa"
    for lang, rx in (("ar", "[؀-ۿ]"), ("ko", "[가-힣]"), ("ja", "[぀-ヿ]"), ("ru", "[Ѐ-ӿ]"), ("zh", "[一-鿿]")):
        if n(rx) > 1500:
            return lang
    for lang, key in (("de", "Metadaten"), ("es", "metadatos"), ("fr", "métadonnées"), ("it", "metadati"), ("pt", "metadados")):
        if key in text:
            return lang
    return "en"


def zstandard():
    try:
        import zstandard
    except ImportError:
        sys.exit("patch_dumpforge: the python module zstandard is missing (pip install zstandard)")
    return zstandard


def self_copies(buf):
    """The compressed copies of the program in `buf`: [(offset, length incl. skippable padding, unpacked ELF)].

    A zstd frame counts when it unpacks to an ELF of at least 1 MiB (the other zstd magics in the file are chance hits or the small home-screen
    tile program)."""
    zstd = zstandard()
    out, i = [], 0
    while True:
        j = bytes(buf).find(ZSTD_MAGIC, i)
        if j < 0:
            return out
        i = j + 4
        part = bytes(buf[j:j + ZSTD_SPAN])
        try:
            dec = zstd.ZstdDecompressor().decompressobj()
            raw = dec.decompress(part)
        except zstd.ZstdError:
            continue
        if not dec.eof or raw[:4] != b"\x7fELF" or len(raw) < COPY_MIN:
            continue
        rest = dec.unused_data
        used = len(part) - len(rest)
        while rest[:4] == SKIP_MAGIC and len(rest) >= 8:                          # padding written by pack_frame
            n = 8 + struct.unpack_from("<I", rest, 4)[0]
            rest, used = rest[n:], used + n
        out.append((j, used, raw))
        i = j + used


def pack_frame(raw, size):
    """`raw` as a zstd frame of exactly `size` bytes: level 22 (the level of the original), the rest a skippable frame."""
    zstd = zstandard()
    frame = zstd.ZstdCompressor(level=22, write_checksum=False, write_content_size=True).compress(raw)
    pad = size - len(frame)
    if pad < 0:
        sys.exit("patch_dumpforge: the repacked copy of the program is %d bytes longer than the old one" % -pad)
    if pad:
        if pad < 8:
            sys.exit("patch_dumpforge: the repacked copy is %d bytes shorter than the old one, too little for a skippable frame (8 bytes)" % pad)
        frame += SKIP_MAGIC + struct.pack("<I", pad - 8) + b"\x00" * (pad - 8)
    assert len(frame) == size and zstd.ZstdDecompressor().decompress(frame, max_output_size=len(raw) + 1) == raw
    return frame


def streams(buf, skip=()):
    """All gzip streams of the program outside the `skip` ranges: (offset, length, unpacked, crc_ok).

    A stream whose trailer does not fit its data is returned too, with crc_ok False. The data behind the header (10 bytes, plus the name of
    an FNAME field, which this tool writes) is read as raw deflate."""
    out, i = [], 0
    while True:
        m = GZ_MAGIC.search(buf, i)
        if not m:
            return out
        j = m.start()
        if any(a <= j < b for a, b in skip):
            i = j + 3
            continue
        body = j + 10
        if buf[j + 3] & 8:                                      # FNAME: a zero-terminated name in front of the data
            body = buf.index(b"\x00", body) + 1
        part = bytes(buf[body:body + 4000000])
        try:
            dec = zlib.decompressobj(-15)
            raw = dec.decompress(part)
            if dec.eof:
                end = body + len(part) - len(dec.unused_data) + 8
                crc, size = struct.unpack_from("<II", buf, end - 8)
                out.append((j, end - j, raw, crc == zlib.crc32(raw) and size == len(raw)))
                i = end
                continue
        except (zlib.error, ValueError, struct.error):
            pass
        i = j + 3


@functools.lru_cache(maxsize=None)                                            # the program and its compressed copy hold the same dictionaries
def deflate(raw):
    """The raw deflate data of `raw`, as small as zopfli makes it."""
    try:
        import zopfli.gzip
    except ImportError:
        sys.exit("patch_dumpforge: the python module zopfli is missing (pip install zopfli)")
    best = None
    for it in (15, 60, 150):
        body = zopfli.gzip.compress(raw, numiterations=it)[10:-8]
        if best is None or len(body) < len(best):
            best = body
    return best


def pack(raw, size):
    """`raw` as a gzip stream of exactly `size` bytes (FNAME fills what the packing leaves)."""
    body = deflate(raw)
    pad = size - (10 + len(body) + 8)
    if pad < 0:
        sys.exit("patch_dumpforge: the repacked dictionary is %d bytes longer than the old one" % -pad)
    head = bytes.fromhex("1f8b08000000000002ff") if pad == 0 else bytes.fromhex("1f8b08080000000002ff") + b"x" * (pad - 1) + b"\x00"
    out = head + body + (zlib.crc32(raw) & 0xFFFFFFFF).to_bytes(4, "little") + (len(raw) & 0xFFFFFFFF).to_bytes(4, "little")
    assert len(out) == size and zlib.decompress(out, 31) == raw
    return out


def leftovers(buf):
    """Every place of the word that is not the certificate: ('plain', offset), ('gzip', offset) or the same inside a compressed copy
    ('copy@offset/plain', offset); the certificate ones are not listed."""
    copies = self_copies(buf)
    skip = [(o, o + n) for o, n, _ in copies]                       # compressed data: the word cannot be read there, the copy is looked at below
    inside = lambda p: any(a <= p < b for a, b in skip)
    left = [("plain", m.start()) for m in re.finditer(rb"(?i)sony", buf)
            if not inside(m.start()) and buf[m.start() - 2:m.start() - 2 + len(CERT)] != CERT]
    left += [("gzip", o) for o, _, raw, _ in streams(buf, skip) if re.search(rb"(?i)sony", raw)]
    for o, _, inner in copies:
        left += [("copy@%d/%s" % (o, kind), p) for kind, p in leftovers(inner)]
    return left


# The page names the maker through a helper of its minified code, ${a(`Sony`)} in 0.6.x; 0.7.0 calls it ${o(`Sony`)}. A rule written with
# ${a(`Sony`)} matches the call of any helper name.
HELPER = "${a(`Sony`)}"
HELPER_RX = r"\$\{[A-Za-z_$][\w$]*\(`Sony`\)\}"


def rule_sub(old, new, text):
    """`text` with every `old` replaced by `new`; in `old`, ${a(`Sony`)} stands for the call of any helper."""
    if HELPER not in old:
        return text.replace(old, new)
    rx = HELPER_RX.join(re.escape(part) for part in old.split(HELPER))
    return re.sub(rx, lambda m: new, text)


def patch_image(data, skip=()):
    """The program `data` (not its compressed copies, the `skip` ranges) with the word out of its dictionaries and strings: (bytes, n_gz, n_plain)."""
    d = bytearray(data)
    inside = lambda p: any(a <= p < b for a, b in skip)
    n_gz = 0
    done = {}                                                                     # original text -> new text
    for off, used, raw, ok in streams(data, skip):
        if not re.search(rb"(?i)sony", raw):
            continue
        if not ok:
            sys.exit("patch_dumpforge: the gzip stream at %d has a wrong CRC and is not in a compressed copy: unknown layout" % off)
        if raw not in done:
            text = raw.decode("utf-8")
            lang = language(text)
            for pat, new in IDENTS:
                text = pat.sub(new, text)
            for old, new in RULES[lang]:
                text = rule_sub(old, new, text)
            if re.search("(?i)sony", text):
                k = re.search("(?i)sony", text).start()
                sys.exit("patch_dumpforge: %s dictionary at %d: a place of the word is left: %r" % (lang, off, text[max(0, k - 60):k + 60]))
            done[raw] = text.encode("utf-8")
        d[off:off + used] = pack(done[raw], used)
        n_gz += 1
    n_plain = 0
    for old, new in PLAIN:
        o, n = old.encode(), new.encode()
        assert len(o) == len(n), old
        i = d.find(o)
        while i >= 0:
            if not inside(i):
                d[i:i + len(o)] = n
                n_plain += 1
            i = d.find(o, i + 1)
    return bytes(d), n_gz, n_plain


def digest_problems(buf):
    """The compressed copies whose SHA-256 in front of the frame (32 bytes, behind the 'PDFGSELF' header) is not the one of the unpacked copy:
    [offset, ...]. Dump Forge checks it after unpacking and refuses a copy that does not match (log: 'self copy ...: failed: SHA-256 mismatch')."""
    return [off for off, _, inner in self_copies(buf) if buf[off - 32:off] != hashlib.sha256(inner).digest()]


def patch(data):
    d = bytearray(data)
    skip = []
    for off, used, inner in self_copies(data):
        if data[off - 32:off] != hashlib.sha256(inner).digest():
            sys.exit("patch_dumpforge: the 32 bytes in front of the compressed copy at %d are not its SHA-256: unknown layout" % off)
        new_inner, g, p = patch_image(inner)
        d[off:off + used] = pack_frame(new_inner, used)
        d[off - 32:off] = hashlib.sha256(new_inner).digest()                        # Dump Forge compares the unpacked copy with this value
        skip.append((off - 32, off + used))
        print("patch_dumpforge: compressed copy at %d: %d dictionaries and %d strings changed, SHA-256 renewed" % (off, g, p))
    out, n_gz, n_plain = patch_image(bytes(d), skip)
    left = leftovers(out)
    if left:
        sys.exit("patch_dumpforge: the word is left outside the certificate at %s: add it to RULES or PLAIN" % left)
    odd = layout_problems(out)
    if odd:
        sys.exit("patch_dumpforge: %s: this Dump Forge is built another way than this tool knows, look at it before it is used" % "; ".join(odd))
    assert len(out) == len(data)
    print("patch_dumpforge: %d dictionaries and %d strings changed" % (n_gz, n_plain))
    return out


def main():
    if len(sys.argv) == 3 and sys.argv[1] == "--check":
        buf = open(sys.argv[2], "rb").read()
        if buf[:4] != b"\x7fELF" or not self_copies(buf):                        # an empty or cut file has no place of the word either
            sys.exit("patch_dumpforge: %s is not the program of Dump Forge with its compressed copy" % sys.argv[2])
        odd = layout_problems(buf)
        if odd:
            sys.exit("patch_dumpforge: %s: %s" % (sys.argv[2], "; ".join(odd)))
        left, bad = leftovers(buf), digest_problems(buf)
        print("patch_dumpforge: %s: %s" % (sys.argv[2], "no place of the word outside the certificate" if not left else "left: %s" % left))
        print("patch_dumpforge: %s: %s" % (sys.argv[2], "SHA-256 of every compressed copy matches" if not bad else "SHA-256 in front of the compressed copy at %s does not match" % bad))
        sys.exit(1 if left or bad else 0)
    if len(sys.argv) != 3:
        sys.exit(__doc__)
    out = patch(open(sys.argv[1], "rb").read())                                   # first all of it: a run that stops leaves no empty file behind
    with open(sys.argv[2], "wb") as f:
        f.write(out)


if __name__ == "__main__":
    main()
