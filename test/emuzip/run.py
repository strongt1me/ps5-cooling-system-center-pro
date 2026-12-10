"""Makes archives (good and bad ones) and runs the emuzip test driver on them: python3 run.py <driver> <work folder>."""
import io, json, os, random, shutil, stat, struct, subprocess, sys, zipfile

drv, work = sys.argv[1], sys.argv[2]
shutil.rmtree(work, ignore_errors=True)
os.makedirs(work)
fails = 0
checks = 0


def param(tid="PPSA12345", cv="01.002.003"):
    return json.dumps({"titleId": tid, "contentVersion": cv}).encode()


rnd = random.Random(5)
BIG = bytes(rnd.getrandbits(8) for _ in range(300000)) + b"abc" * 300000     # stored blocks and long matches over 32 KiB
GOOD = {
    "eboot.bin": b"\x7fELF" + b"E" * 2000,
    "sce_sys/param.json": param(),
    "sce_sys/icon0.png": b"PNG" * 100,
    "data/roms/big.bin": BIG,
    "data/empty.txt": b"",
    "mediadir/name with space.txt": b"x" * 77,
}


def make(name, files, prefix="", method=zipfile.ZIP_DEFLATED, z64=False, extra=None):
    p = os.path.join(work, name)
    with zipfile.ZipFile(p, "w", method) as z:
        for n, d in files.items():
            zi = zipfile.ZipInfo(prefix + n)
            zi.compress_type = method
            zi.create_system = 3
            zi.external_attr = (stat.S_IFREG | 0o644) << 16
            with z.open(zi, "w", force_zip64=z64) as f:
                f.write(d)
        if extra:
            extra(z)
    return p


def run(path, tid="PPSA12345", stop=None):
    out = os.path.join(work, "out")
    shutil.rmtree(out, ignore_errors=True)
    os.makedirs(out)
    args = [drv, path, tid, out] + ([str(stop)] if stop else [])
    r = subprocess.run(args, capture_output=True, text=True, timeout=120)
    if r.returncode != 0 or r.stderr:
        print("driver failed:", r.returncode, r.stderr[-1500:])
    return r.stdout.strip(), out


def check(cond, what):
    global fails, checks
    checks += 1
    if not cond:
        fails += 1
        print("FAIL:", what)


def same_tree(out, files):
    got = {}
    for root, dirs, names in os.walk(out):
        for n in names:
            p = os.path.join(root, n)
            got[os.path.relpath(p, out).replace(os.sep, "/")] = open(p, "rb").read()
        for d in dirs:
            m = stat.S_IMODE(os.stat(os.path.join(root, d)).st_mode)
            check(m == 0o777, "folder mode %s %o" % (d, m))
    for n in got:
        m = stat.S_IMODE(os.stat(os.path.join(out, n)).st_mode)
        check(m == 0o777, "file mode %s %o" % (n, m))
    check(got == files, "tree differs: %s / %s" % (sorted(got), sorted(files)))


def good(name, tid="PPSA12345", **kw):
    p = make(name, kw.pop("files", GOOD), **kw)
    line, out = run(p, tid)
    total = sum(len(v) for v in GOOD.values())
    check(line == "ok 01.002.003 %d %d" % (total, len(GOOD)), "%s: %s" % (name, line))
    same_tree(out, GOOD)


def bad(name, path_or_files, needle, tid="PPSA12345", **kw):
    p = path_or_files if isinstance(path_or_files, str) else make(name, path_or_files, **kw)
    line, out = run(p, tid)
    check(line.startswith("error ") and needle in line, "%s: %s" % (name, line))


os.umask(0o022)
good("flat.zip")
good("nested.zip", prefix="PPSA12345/")
good("three.zip", prefix="a/b/c/")
good("stored.zip", method=zipfile.ZIP_STORED)
good("zip64.zip", z64=True)

# a folder entry and a file outside the app folder
p = os.path.join(work, "outside.zip")
with zipfile.ZipFile(p, "w", zipfile.ZIP_DEFLATED) as z:
    z.writestr("README.txt", "readme")
    z.writestr("app/", "")
    for n, d in GOOD.items():
        z.writestr("app/" + n, d)
line, out = run(p)
check(line.startswith("ok "), "outside: " + line)
check(not os.path.exists(os.path.join(out, "README.txt")), "a file outside the app folder was written")

# data in front of the archive (a self-extractor)
raw = open(os.path.join(work, "flat.zip"), "rb").read()
p = os.path.join(work, "prefixed.zip")
open(p, "wb").write(b"#!/bin/sh\n" * 20 + raw)
line, out = run(p)
check(line.startswith("ok "), "prefixed: " + line)
same_tree(out, GOOD)

line, out = run(os.path.join(work, "flat.zip"), stop=1000)
check(line == "stopped", "stop: " + line)

bad("wrongid.zip", GOOD, "anderes Programm", tid="PPSA99999")
bad("noeboot.zip", {k: v for k, v in GOOD.items() if k != "eboot.bin"}, "kein Programm")
bad("noparam.zip", {k: v for k, v in GOOD.items() if k != "sce_sys/param.json"}, "kein Programm")
bad("badparam.zip", dict(GOOD, **{"sce_sys/param.json": b"{not json"}), "param.json")
bad("deep.zip", GOOD, "kein Programm", prefix="a/b/c/d/")
two = {("one/" + k): v for k, v in GOOD.items()}
two.update({("two/" + k): v for k, v in GOOD.items()})
bad("two.zip", two, "mehrere Programme")
for i, evil in enumerate(["../evil.txt", "a/../../evil", "/abs.txt", "x\\y", "a//b", "./c"]):
    p = make("path%d.zip" % i, dict(GOOD, **{evil: b"e"}))
    line, out = run(p)
    check(line.startswith("error ") and "Dateinamen" in line, "path %r: %s" % (evil, line))
check(not os.path.exists(os.path.join(work, "evil.txt")), "a path escape wrote a file")


def link(z):
    zi = zipfile.ZipInfo("link")
    zi.create_system = 3
    zi.external_attr = (stat.S_IFLNK | 0o777) << 16
    z.writestr(zi, "/etc/passwd")


bad("symlink.zip", GOOD, "Verknüpfungen", extra=link)

with __import__("warnings").catch_warnings():
    __import__("warnings").simplefilter("ignore")
    p = make("dup.zip", GOOD, extra=lambda z: z.writestr("eboot.bin", "again"))
bad("dup.zip", p, "doppelt")
p = make("dupdir.zip", dict(GOOD, **{"data": b"a file with a folder's name"}))
line, out = run(p)
check(line.startswith("error "), "file and folder of one name: " + line)

# a broken byte in the data: the CRC does not fit
raw = bytearray(open(os.path.join(work, "stored.zip"), "rb").read())
i = raw.find(b"PNGPNG")
raw[i + 10] ^= 0xFF
p = os.path.join(work, "crc.zip")
open(p, "wb").write(raw)
bad("crc.zip", p, "beschädigt")

# an entry that announces less than it unpacks to (a bomb in miniature)
raw = bytearray(open(os.path.join(work, "flat.zip"), "rb").read())
i = 0
while True:
    i = raw.find(b"PK\x01\x02", i)
    if i < 0:
        break
    nl = struct.unpack_from("<H", raw, i + 28)[0]
    if raw[i + 46:i + 46 + nl] == b"data/roms/big.bin":
        struct.pack_into("<I", raw, i + 24, 1000)
    i += 4
p = os.path.join(work, "bomb.zip")
open(p, "wb").write(raw)
bad("bomb.zip", p, "beschädigt")

# the encryption flag
raw = bytearray(open(os.path.join(work, "flat.zip"), "rb").read())
i = raw.find(b"PK\x01\x02")
raw[i + 8] |= 1
p = os.path.join(work, "enc.zip")
open(p, "wb").write(raw)
bad("enc.zip", p, "verschlüsselt")

# not a ZIP, and one cut short
p = os.path.join(work, "no.zip")
open(p, "wb").write(b"hello" * 100)
bad("no.zip", p, "kein ZIP")
open(p, "wb").write(open(os.path.join(work, "flat.zip"), "rb").read()[:-40])
bad("cut.zip", p, "kein ZIP")

# garbage in many places must never crash or write outside
raw = open(os.path.join(work, "flat.zip"), "rb").read()
for k in range(400):
    m = bytearray(raw)
    for _ in range(rnd.randint(1, 6)):
        m[rnd.randrange(len(m))] = rnd.getrandbits(8)
    p = os.path.join(work, "fuzz.zip")
    open(p, "wb").write(m)
    line, out = run(p)
    check(line.startswith(("ok", "error")), "fuzz %d: %r" % (k, line[:200]))
    for root, dirs, names in os.walk(out):
        for n in names:
            check(not os.path.islink(os.path.join(root, n)), "fuzz made a link")

# a small file the drive does not take is an error, not a finished download
os.environ["FAIL_SMALL_SYNC"] = "1"
bad("small file not synced", GOOD, "schreiben")
del os.environ["FAIL_SMALL_SYNC"]

print("%d checks, %d failed" % (checks, fails))
sys.exit(1 if fails else 0)
