"""The archives for the part of test.c about unpacking (unpack.inc): python3 archives.py <klein.7z> <folder>"""
import os, sys, zipfile
src, d = sys.argv[1], sys.argv[2]
os.makedirs(d, exist_ok=True)
def z(name, entries, method=8):
    with zipfile.ZipFile(os.path.join(d, name), "w", method) as f:
        for n, b in entries: f.writestr(n, b)
z("Sammlung.zip", [("Spiel/a.txt", "eins"), ("Spiel/tief/b.txt", "zwei"), ("Spiel/leer/", ""), ("c.txt", "drei"), ("Ünicode.txt", "vier")])
z("zwei.zip", [("d.txt", "1"), ("D.txt", "2")])
z("davor.zip", [("d", "datei"), ("d/e.txt", "innen"), ("x/y", "zuerst"), ("x", "danach")])      # a file before the folder of its name, and after it
z("weg.zip", [("w.txt", "weg")])
z("teil-kaputt.zip", [("gut.txt", "gut"), ("schlecht.txt", "x" * 400)], 0)
p = os.path.join(d, "teil-kaputt.zip"); b = bytearray(open(p, "rb").read()); b[b.find(b"xxxx") + 9] ^= 1; open(p, "wb").write(b)
z("eins.zip", [("Wurzel/x.txt", "x"), ("Wurzel/y/z.txt", "z")])
z("gross.zip", [("gross%d.bin" % i, bytes(30 << 20)) for i in range(40)])
z("lang.zip", [("n" * 200 + "/" + "m" * 250 + ".txt", "x"), ("/".join(["o" * 200] * 6), "x")])
zi = zipfile.ZipInfo("verweis"); zi.create_system = 3; zi.external_attr = 0o120777 << 16
with zipfile.ZipFile(os.path.join(d, "link.zip"), "w") as f: f.writestr(zi, "/data"); f.writestr("echt.txt", "ja")
s = open(src, "rb").read(); open(os.path.join(d, "klein.7z"), "wb").write(s)
for i in range(0, len(s), 90): open(os.path.join(d, "teile.7z.%03d" % (i // 90 + 1)), "wb").write(s[i:i + 90])
open(os.path.join(d, "kein.zip"), "w").write("kein Archiv")
