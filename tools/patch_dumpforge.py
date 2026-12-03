#!/usr/bin/env python3
"""Takes the name of the console maker out of Dump Forge's texts (PS5 Cooling & System Center - Pro: no vendor name in any text of the program).

usage: patch_dumpforge.py <ps5-dump-forge.elf> <out.elf>
       patch_dumpforge.py --check <ps5-dump-forge.elf>

Dump Forge 0.6.1 names the maker in its "Restore metadata online" texts (the metadata of a game comes from the official update server): in the
dictionaries of its web page and in its command line help and messages. Only these places are changed, the length of the file stays the same:

1. The web page ships one gzip dictionary per language (11 languages, 10 of them twice in the program). Each is unpacked, the phrase is
   replaced by "official" in the language ("von Sonys Update-Server" -> "vom offiziellen Update-Server"), packed again with zopfli and padded
   to exactly the old length with the FNAME field of the gzip header (RFC 1952: a name of any length, ignored by every reader), so that no
   offset in the file moves. Needs the python module zopfli (pip install zopfli); the repacked stream must not be longer than the old one.
2. Texts of the command line help and of the messages are length-prefixed or pooled strings of the Rust program: each is replaced by a
   text of the same length ("Sony's" -> "online" and the like; the table PLAIN).

Not changed: the certificate name in the DER trust anchor ("Sony Computer Entertainment Inc." inside the root certificate the program
checks the official update server against): it is not text, a change would break the certificate check. --check lists every place where the
word is left and exits with 1 when one is not that certificate.

Dump Forge is GPL-3.0-or-later (quer3q); the result is a modified copy: see third_party/dump_forge/ORIGIN.md. A newer Dump Forge needs its texts
looked at again: a dictionary with a phrase not in RULES stops the run with the text in question.
"""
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
           ("Sony's metadata", "The official metadata")],
    "de": [("von Sonys Update-Server", "vom offiziellen Update-Server"),
           ("Legt Sonys Metadaten", "Legt die offiziellen Metadaten"),
           ("Sonys Metadaten anwenden?", "Die offiziellen Metadaten anwenden?"),
           ("Sonys Metadaten", "Die offiziellen Metadaten")],
    "es": [("servidor de actualizaciones de Sony", "servidor oficial de actualizaciones"),
           ("metadatos de Sony", "metadatos oficiales")],
    "fr": [("serveur de mises à jour de Sony", "serveur officiel de mises à jour"),
           ("métadonnées de Sony", "métadonnées officielles")],
    "it": [("server degli aggiornamenti di Sony", "server ufficiale degli aggiornamenti"),
           ("metadati di Sony", "metadati ufficiali")],
    "pt": [("servidor de atualizações da Sony", "servidor oficial de atualizações"),
           ("metadados da Sony", "metadados oficiais")],
    "ru": [("с сервера обновлений Sony", "с официального сервера обновлений"),
           ("сервера обновлений Sony", "официального сервера обновлений"),
           ("Метаданные Sony", "Официальные метаданные"),
           ("метаданные Sony", "официальные метаданные")],
    "ja": [(" Sony のアップデートサーバー", "公式のアップデートサーバー"),
           ("Sony のアップデートサーバー", "公式のアップデートサーバー"),
           (" Sony のメタデータ", "公式のメタデータ"),
           ("Sony のメタデータ", "公式のメタデータ")],
    "ko": [("Sony 업데이트 서버", "공식 업데이트 서버"),
           ("Sony 메타데이터", "공식 메타데이터")],
    "zh": [(" Sony 的更新服务器", "官方更新服务器"),
           ("Sony 的更新服务器", "官方更新服务器"),
           (" Sony 的元数据", "官方元数据"),
           ("Sony 的元数据", "官方元数据"),
           (" Sony 元数据", "官方元数据"),
           ("Sony 元数据", "官方元数据")],
    # the page calls ${a(`Sony`)} (a helper that sets the name): "the update server of Sony" -> "the official update server",
    # "the metadata from Sony" -> "the official metadata"
    "ar": [("خادم تحديثات ${a(`Sony`)}", "خادم التحديثات الرسمي"),
           ("من ${a(`Sony`)}", "الرسمية")],
}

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
]

GZ_MAGIC = re.compile(rb"\x1f\x8b\x08[\x00\x08]\x00\x00\x00\x00\x02\xff")   # as Dump Forge writes it (and as this tool writes it back)


def language(text):
    """Which dictionary this is, by the script most of it is written in (the Latin ones by a word of the metadata texts)."""
    def n(rx):
        return len(re.findall(rx, text))
    for lang, rx in (("ar", "[؀-ۿ]"), ("ko", "[가-힣]"), ("ja", "[぀-ヿ]"), ("ru", "[Ѐ-ӿ]"), ("zh", "[一-鿿]")):
        if n(rx) > 1500:
            return lang
    for lang, key in (("de", "Metadaten"), ("es", "metadatos"), ("fr", "métadonnées"), ("it", "metadati"), ("pt", "metadados")):
        if key in text:
            return lang
    return "en"


def streams(buf):
    """All gzip streams of the program: (offset, length, unpacked, crc_ok).

    A stream whose trailer does not fit its data is returned too, with crc_ok False: the second copy of the main bundle in Dump Forge 0.6.1
    is such a one (its data decodes to the text of the first copy up to a point and to word salad after it; nothing in the program points
    at that copy). The data behind the header (10 bytes, plus the name of an FNAME field, which this tool writes) is read as raw deflate."""
    out, i = [], 0
    while True:
        m = GZ_MAGIC.search(buf, i)
        if not m:
            return out
        j = m.start()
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
    """Every place of the word that is not the certificate: ('plain', offset) or ('gzip', offset); the certificate ones are not listed."""
    left = [("plain", m.start()) for m in re.finditer(rb"(?i)sony", buf) if buf[m.start() - 2:m.start() - 2 + len(CERT)] != CERT]
    left += [("gzip", o) for o, _, raw, _ in streams(buf) if re.search(rb"(?i)sony", raw)]
    return left


def patch(data):
    d = bytearray(data)
    n_gz = 0
    found = streams(data)
    good = [(raw, None) for _, _, raw, ok in found if ok and b"Sony" in raw]     # [(original text, its new text)], filled below
    done = {}                                                                     # original text -> new text
    for off, used, raw, ok in found:
        if b"Sony" not in raw:
            continue
        if not ok:
            # a damaged copy: take the new text of the intact stream whose text begins the same (a copy of it, the data after the point of
            # damage being salad), so that the copy reads as it should if anything ever reads it
            twins = [r for r, _ in good if r[:20000] == raw[:20000]]
            if len(twins) != 1:
                sys.exit("patch_dumpforge: the damaged stream at %d has no intact twin (%d found)" % (off, len(twins)))
            raw = twins[0]
        if raw not in done:
            text = raw.decode("utf-8")
            lang = language(text)
            for old, new in RULES[lang]:
                text = text.replace(old, new)
            if "Sony" in text:
                k = text.find("Sony")
                sys.exit("patch_dumpforge: %s dictionary at %d: a place of the word is left: %r" % (lang, off, text[max(0, k - 60):k + 60]))
            done[raw] = text.encode("utf-8")
        d[off:off + used] = pack(done[raw], used)
        n_gz += 1
    n_plain = 0
    for old, new in PLAIN:
        o, n = old.encode(), new.encode()
        assert len(o) == len(n), old
        c = bytes(d).count(o)
        if c:
            d = bytearray(bytes(d).replace(o, n))
            n_plain += c
    left = leftovers(bytes(d))
    if left:
        sys.exit("patch_dumpforge: the word is left outside the certificate at %s: add it to RULES or PLAIN" % left)
    assert len(d) == len(data)
    print("patch_dumpforge: %d dictionaries and %d strings changed" % (n_gz, n_plain))
    return bytes(d)


def main():
    if len(sys.argv) == 3 and sys.argv[1] == "--check":
        left = leftovers(open(sys.argv[2], "rb").read())
        print("patch_dumpforge: %s: %s" % (sys.argv[2], "no place of the word outside the certificate" if not left else "left: %s" % left))
        sys.exit(1 if left else 0)
    if len(sys.argv) != 3:
        sys.exit(__doc__)
    open(sys.argv[2], "wb").write(patch(open(sys.argv[1], "rb").read()))


if __name__ == "__main__":
    main()
