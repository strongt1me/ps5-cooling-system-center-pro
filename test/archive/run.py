import os, shutil, struct, subprocess, sys, random, zipfile, zlib
from concurrent.futures import ThreadPoolExecutor
CLI, W = os.path.abspath(sys.argv[1]), os.path.abspath(sys.argv[2])
shutil.rmtree(W, ignore_errors=True); os.makedirs(W + "/src/Ordner/tief"); os.chdir(W)
good = bad = 0
def ck(name, c, extra=""):
    global good, bad
    if c: good += 1
    else: bad += 1; print("FAIL", name, str(extra)[:600])
def cli(*a):
    p = subprocess.run([CLI, *a], stdout=subprocess.PIPE, stderr=subprocess.PIPE, timeout=170)
    if p.returncode: ck("cli " + " ".join(a), False, p.stderr.decode("utf-8", "replace")[-1500:])
    return p.stdout.decode("utf-8", "replace")
random.seed(5)
words = [bytes(random.choices(b"abcdefghijklmnopqrstuvwxyz ", k=random.randint(3, 9))) for _ in range(900)]
files = {
    "leer.txt": b"", "Notiz für dich.txt": "Grüße\n".encode() * 3, "Ordner/text.txt": b" ".join(random.choices(words, k=260000)),
    "Ordner/tief/zufall.bin": random.randbytes(700000), "Ordner/null.bin": bytes(3000000), "日本語.txt": b"x" * 77, "eins.bin": b"\x01",
    # code: calls and jumps, so that the branch filters have something to do
    "programm.exe": b"MZ" + b"".join(random.choices([b"\xe8" + struct.pack("<i", 4000 * i) for i in range(-60, 60)] + [b"\x0f\x84" + struct.pack("<i", 900 * i) for i in range(9)] + [b"\x55\x48\x89\xe5\x90", b"\x8b\x45\xf8\xc3"], k=160000)),
}
for n, d in files.items(): open("src/" + n, "wb").write(d)
def check(name, args, want=files, mode="sum"):
    o = cli(mode, *args); got = {}
    for l in o.splitlines():
        if l.startswith("ok "): _, c, n, f = l.split(" ", 3); got[f] = (c, int(n))
    exp = {f: ("%08x" % zlib.crc32(d), len(d)) for f, d in want.items()}
    ck(name, got == exp and "extract 0" in o, o[-500:])
    return o

# ---- ZIP by Python
def z(name, method=8, **k):
    with zipfile.ZipFile(name, "w", method) as f:
        for n, d in files.items(): f.writestr(n, d)
    return name
check("zip deflate", [z("a.zip")]); check("zip gespeichert", [z("b.zip", 0)]); check("zip lzma", [z("c.zip", 14)])
o = cli("sum", z("bz.zip", 12)); ck("bzip2 wird genannt", "(BZip2)" in o and "extract -1" in o, o)
o = cli("list", "a.zip"); ck("Zahlen", "files 8 folders 2 others 0" in o, o)
open("sfx.zip", "wb").write(b"#!/bin/sh\n" + bytes(5000) + open("a.zip", "rb").read()); check("etwas davor", ["sfx.zip"])
open("anh.zip", "wb").write(open("a.zip", "rb").read() + bytes(300)); check("etwas dahinter", ["anh.zip"])
raw = open("a.zip", "rb").read()
def with_names(name, pairs, flags=None, attr=None, create=3):
    with zipfile.ZipFile(name, "w") as f:
        for i, (n, d) in enumerate(pairs):
            zi = zipfile.ZipInfo("x" * 4 + str(i)); zi.create_system = create
            zi.external_attr = (attr or {}).get(n, 0); zi.orig_filename = zi.filename = n if isinstance(n, str) else n.decode("latin1"); f.writestr(zi, d)
    return name
o = cli("list", with_names("weg.zip", [("gut.txt", b"1"), ("../boese.txt", b"2")])); ck("..: abgelehnt", o.startswith("open -1") and "hinausführen" in o, o)
o = cli("list", with_names("weg2.zip", [("a\\..\\..\\boese.txt", b"2")])); ck("..\\: abgelehnt", o.startswith("open -1"), o)
o = cli("list", with_names("abs.zip", [("/etc/x", b"1"), ("./a//b.txt", b"2"), ("C:/w.txt", b"3"), ("was?.txt", b"4"), ("win\\pfad\\d.txt", b"5"), ("a..b/c...txt", b"6")]))
ck("Namen bereinigt", all(x in o for x in (" etc/x\n", " a/b.txt\n", " C_/w.txt\n", " was_.txt\n", " win/pfad/d.txt\n", " a..b/c...txt\n")), o)
o = cli("list", with_names("twin.zip", [("a.txt", b"1"), ("A.TXT", b"2"), ("Ä.txt", b"3"), ("ä.txt", b"4"), ("ö.txt", b"5"), ("d", b"6"), ("d/e", b"7")]))
ck("doppelte Namen", o.count("f2 ") == 2 and "f2 1 A.TXT" in o and "f2 1 ä.txt" in o and "f2d 1 d\n" in o, o)
# letters beside the alphabets (review 22.12.2026): a stick takes each pair for one name
pairs = [("Šport.txt", "šport.txt"), ("ŻÓŁĆ.txt", "żółć.txt"), ("Ğöl.txt", "ğöl.txt"), ("Ÿ.txt", "ÿ.txt"), ("Ґанок.txt", "ґанок.txt"), ("Άλφα.txt", "άλφα.txt"),
         ("Ạ.txt", "ạ.txt"), ("ＡＢ.txt", "ａｂ.txt"), ("Ňa.txt", "ňa.txt"), ("Őr.txt", "őr.txt")]
o = cli("list", with_names("twin2.zip", [(n, b"1") for p in pairs for n in p] + [("ı.txt", b"1"), ("I.txt", b"1"), ("ß.txt", b"1"), ("SS.txt", b"1")]))
ck("doppelte Namen, weitere Schriften", o.count("f2 ") == len(pairs) and all("f2 1 %s\n" % p[1] in o for p in pairs), o)
o = cli("sum", with_names("link.zip", [("l", b"/data"), ("f", b"1")], attr={"l": 0o120777 << 16, "f": 0o100644 << 16})); ck("Verknüpfung ausgelassen", "others 1" in o and "ok" in o and " l\n" not in o, o)
def patch(name, src, fn):
    b = bytearray(open(src, "rb").read()); fn(b); open(name, "wb").write(b); return name
def cp(b):   # a name in the code page of DOS without the UTF-8 mark
    for p in (b.find(b"PK\x03\x04"), b.find(b"PK\x01\x02")): i = b.find(b"mXrz.txt", p); b[i + 1] = 0x84
o = cli("list", patch("cp437.zip", with_names("cp0.zip", [("mXrz.txt", b"1")]), cp)); ck("Codepage 437", " märz.txt" in o, o)
def crypt(b): i = b.find(b"PK\x01\x02"); b[i + 8] |= 1
o = cli("sum", patch("kennwort.zip", "a.zip", crypt)); ck("Kennwort: Liste ja, entpacken nein", "Kennwort" in o and "extract -1" in o and "files 8" in o, o)
def flip(b): i = b.find("zufall.bin".encode()) + 5000; b[i] ^= 1
o = cli("sum", patch("kaputt.zip", "a.zip", flip)); ck("falsche Prüfsumme", "beschädigt" in o and "extract -1" in o and "bad " in o, o)
open("halb.zip", "wb").write(raw[:len(raw) // 2]); o = cli("sum", "halb.zip"); ck("abgeschnitten", "Ende des Archivs fehlt" in o, o)
# a drive that does not answer is not "this is no archive", with something before the ZIP as well (review 22.12.2026): -1 is what the file is, else the reading
for n in ("a.zip", "sfx.zip"): o = cli("broken", n); ck("Lesefehler: " + n, o.startswith("open -") and not o.startswith("open -1 ") and "kein ZIP" not in o, o)
open("kein.zip", "wb").write(b"hallo welt" * 9); o = cli("sum", "kein.zip"); ck("kein Archiv", "kein ZIP- oder 7z-Archiv" in o, o)
open("winzig.zip", "wb").write(b"PK"); o = cli("sum", "winzig.zip"); ck("winzig", "open -1" in o, o)
open("r.rar", "wb").write(b"Rar!\x1a\x07\x01\x00" + bytes(90)); o = cli("sum", "r.rar"); ck("RAR", "RAR" in o, o)
def bomb(b): i = b.find(b"PK\x01\x02"); b[i + 24:i + 28] = struct.pack("<I", 5)     # says 5 bytes, holds none
o = cli("sum", patch("luege.zip", "a.zip", bomb)); ck("falsche Größe", "extract -1" in o, o)
with zipfile.ZipFile("leer.zip", "w"): pass
o = cli("sum", "leer.zip"); ck("leeres ZIP", "files 0" in o and "extract 0" in o, o)
with zipfile.ZipFile("z64.zip", "w", 8) as f:
    for n, d in files.items():
        with f.open(zipfile.ZipInfo(n), "w", force_zip64=True) as h: h.write(d)
check("ZIP64-Felder", ["z64.zip"])
with zipfile.ZipFile("viele.zip", "w") as f:
    for i in range(70000): f.writestr(f"v/{i % 300}/{i}.txt", b"")
o = cli("list", "viele.zip"); ck("70000 Einträge (ZIP64)", "files 70000 folders 301" in o, o[:200])
def cut(name, size):
    b = open(name, "rb").read(); r = []
    for i in range(0, len(b), size): r.append(f"{name}.{i // size + 1:03d}"); open(r[-1], "wb").write(b[i:i + size])
    return r
check("ZIP in Stücken (.001)", cut("a.zip", 300000))

# ---- 7-Zip
S = os.environ.get("SEVENZIP") or "/mnt/c/Program Files/7-Zip/7z.exe"
fuzzed = ["a.zip", "c.zip"]
if not os.path.exists(S): print("7-Zip fehlt: 7z-Teil nicht geprüft")
else:
    X = "C:\\Users\\Public\\ps5tm-arc-%d" % os.getpid() if S.startswith("/mnt/") else W + "/7"
    P = "/mnt/c/Users/Public/ps5tm-arc-%d" % os.getpid() if S.startswith("/mnt/") else X      # Windows' 7-Zip works best on a Windows drive
    shutil.copytree("src", P + "/src")
    def pack(name, *opt, what="."):
        p = subprocess.run([S, "a", "-bso0", "-bsp0", "-y", *opt, X + ("\\" if S.startswith("/mnt/") else "/") + name, what], cwd=P + "/src", stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
        ck("7-Zip packt " + name, p.returncode == 0, p.stdout.decode("latin1"))
        r = sorted(f for f in os.listdir(P) if f.startswith(name))
        for f in r: shutil.copy(P + "/" + f, f)
        return r
    jobs = {
        "lzma2.7z": ["-m0=lzma2"], "lzma.7z": ["-m0=lzma"], "einzeln.7z": ["-ms=off"], "ppmd.7z": ["-m0=ppmd:mem=24m"], "copy.7z": ["-m0=copy"], "deflate.7z": ["-m0=deflate"], "deflate64.7z": ["-m0=deflate64"],
        "bcj2.7z": ["-m0=bcj2", "-m1=lzma:d23", "-m2=lzma:d19", "-m3=lzma:d19", "-mb0:1", "-mb0s1:2", "-mb0s2:3"], "bcj.7z": ["-m0=bcj", "-m1=lzma2"], "delta.7z": ["-m0=delta:4", "-m1=lzma2"],
        "arm64.7z": ["-m0=arm64", "-m1=lzma2"], "arm.7z": ["-m0=arm", "-m1=lzma"], "armt.7z": ["-m0=armt", "-m1=lzma"], "ppc.7z": ["-m0=ppc", "-m1=lzma2"], "sparc.7z": ["-m0=sparc", "-m1=lzma2"], "ia64.7z": ["-m0=ia64", "-m1=lzma2"], "riscv.7z": ["-m0=riscv", "-m1=lzma2"],
        "ultra.7z": ["-mx9"], "kopf.7z": ["-mhc=off"], "gross.7z": ["-m0=lzma2:d=256m"], "teile.7z": ["-v400k"],
        "d64.zip": ["-tzip", "-mm=Deflate64"], "lz.zip": ["-tzip", "-mm=LZMA"], "fest.zip": ["-tzip", "-mx9"], "zteile.zip": ["-tzip", "-v500k"],
    }
    with ThreadPoolExecutor(6) as ex: made = dict(zip(jobs, ex.map(lambda j: pack(j[0], *j[1]), jobs.items())))
    with ThreadPoolExecutor(6) as ex: list(ex.map(lambda n: check(n, made[n]), jobs))
    ck("Teile sind mehrere", len(made["teile.7z"]) > 2 and len(made["zteile.zip"]) > 2, made)
    o = cli("list", "lzma2.7z"); ck("7z Zahlen", "info 7z files 8 folders 2 others 0" in o, o)
    o = cli("sum", *made["teile.7z"][:-1]); ck("7z: ein Teil fehlt", "Teil des Archivs fehlt" in o or "beschädigt" in o, o)
    o = cli("sum", *pack("pw.7z", "-pgeheim")); ck("7z Kennwort", "Kennwort" in o and "extract -1" in o and "files 8" in o, o)
    o = cli("sum", *pack("pwh.7z", "-pgeheim", "-mhe=on")); ck("7z Kennwort, auch die Liste", "open -1" in o and "Kennwort" in o, o)
    o = cli("sum", *pack("bz.7z", "-m0=bzip2")); ck("7z BZip2", "(BZip2)" in o and "extract -1" in o, o)
    o = cli("sum", *pack("pw.zip", "-tzip", "-pgeheim")); ck("ZIP Kennwort", "Kennwort" in o, o)
    def mid(b): b[len(b) // 2] ^= 0x40
    for n in ("lzma2.7z", "ppmd.7z", "bcj2.7z", "deflate64.7z"):
        o = cli("sum", patch("k-" + n, n, mid)); ck("kaputt: " + n, "extract -1" in o and "beschädigt" in o, o[-300:])
    o = cli("last", "lzma2.7z"); ck("nur der letzte aus einem Block", o.count("\nok ") == 1 and "extract 0" in o, o)
    # small ones for the changed bytes: many rounds
    shutil.rmtree(P + "/src"); os.makedirs(P + "/src/o")
    open(P + "/src/o/a.txt", "wb").write(files["Ordner/text.txt"][:9000]); open(P + "/src/b.exe", "wb").write(files["programm.exe"][:20000]); open(P + "/src/leer", "wb").close()
    for n in ("lzma2.7z", "lzma.7z", "kopf.7z", "ppmd.7z", "bcj2.7z", "bcj.7z", "delta.7z", "deflate64.7z", "d64.zip", "lz.zip", "fest.zip"):
        o = jobs[n]; o = [x.replace("24m", "1m").replace("lzma2:d=256m", "lzma2") for x in o]; fuzzed += pack("f-" + n, *o)
    shutil.rmtree(P)
small = []
for f in ("s1.zip", "s2.zip"):
    with zipfile.ZipFile(f, "w", 8) as h: h.writestr("a/b.txt", files["Ordner/text.txt"][:5000]); h.writestr("c", b"")
    small.append(f)
with ThreadPoolExecutor(6) as ex:
    for f, o in ex.map(lambda f: (f, cli("fuzz", os.environ.get("ROUNDS", "4000"), f)), small[:1] + [f for f in fuzzed if f.startswith("f-")]): ck("verändert: " + f, o.startswith("rounds"), o); print("  ", f, o.strip())
print(f"{good} ok, {bad} FAIL"); sys.exit(1 if bad else 0)
