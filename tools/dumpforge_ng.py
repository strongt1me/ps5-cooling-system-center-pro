#!/usr/bin/env python3
"""AMPR EMU NG überall auf dem neuesten Stand: in der App, im eigenen Bau von Dump Forge und für Kraken Mount (Skill ampr-ng-aktuell).

  python -X utf8 tools/dumpforge_ng.py check [--fork DIR] [--json]
      Liest nur. Vergleicht die neuesten Veröffentlichungen (Dump Forge, AMPR EMU NG, Kraken Mount) mit dem, was die App
      mitbringt: die NG-Dateien der App (third_party/ampr_emu), die NG im eingebetteten Dump Forge (aus dem zstd-Rahmen gelesen),
      die NG in Kraken Mount (aus der ELF gelesen) und, mit --fork, die NG im Zweig des eigenen Dump-Forge-Baus.
      Exit-Code 1, wenn etwas zu tun ist.

  python3 tools/dumpforge_ng.py swap --fork DIR [--version vX.Y.Z] [--ng-src DIR]
      In WSL, im Klon des Dump-Forge-Zweigs: setzt die AMPR EMU NG (Vorgabe: die neueste Veröffentlichung) als mitgebrachte
      Laufzeit ein. Lädt libSceAmpr.sprx und SHA256SUMS der Veröffentlichung (Prüfsumme, SELF-Kopf und Kennung werden
      geprüft), baut das Quellarchiv aus dem Tag (git archive, Klon in --ng-src, Vorgabe ~/ng-src), ändert die Festwerte in
      runtime.rs (Fassung, SHA-256, Größe; ältere Veröffentlichungen bleiben per SHA-256 erkannt), ergänzt NG_RELEASES im
      mitgelieferten ps5upload-fpkg (mit Vendor-Patch) und schreibt READMEs und Hinweise um. Committet nichts.
      Danach: cargo fmt, Tests, den Absatz TODO(ng-notes) in vendor/ampr-emu-ng/README.md von Hand schreiben, lokal committen,
      bash tools/build-dumpforge-own.sh (siehe .claude/skills/ampr-ng-aktuell/SKILL.md).

Netz: die GitHub-CLI (gh) wenn vorhanden, sonst die offene API. Keine persönlichen Daten in Anfragen.
"""
import argparse
import glob
import hashlib
import json
import os
import re
import shutil
import subprocess
import sys
import tempfile
import urllib.request

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)
sys.path.insert(0, HERE)
from upstream_check import api  # noqa: E402  (gh oder offene API, wie upstream_check)

NG_REPO = "quer3q/ampr-emu-ng"
DF_REPO = "quer3q/ps5-dump-forge"
KR_REPO = "quer3q/kraken-mount"
UA = {"User-Agent": "ps5tm-upstream-check"}
SELF_MAGIC = bytes.fromhex("4F153D1D")
VER_RX = re.compile(rb"ampr-emu-ng (\d+(?:\.\d+)+)")


def vt(v):
    """'v0.5.4' -> (0, 5, 4); alles andere -> ()"""
    v = v.strip().lstrip("vV")
    return tuple(int(x) for x in v.split(".")) if re.fullmatch(r"\d+(\.\d+)+", v) else ()


def vs(t):
    return ".".join(str(x) for x in t)


def fetch(url):
    req = urllib.request.Request(url, headers=UA)
    with urllib.request.urlopen(req, timeout=120) as f:
        return f.read()


def releases(repo):
    """Veröffentlichungen ohne Entwürfe und Vorabfassungen, deren Tag eine reine Zahlenfassung ist, neueste zuerst."""
    out = []
    for r in api("repos/%s/releases?per_page=50" % repo):
        if r.get("draft") or r.get("prerelease") or not vt(r["tag_name"]):
            continue
        out.append(r)
    out.sort(key=lambda r: vt(r["tag_name"]), reverse=True)
    return out


def ng_release_sums(rel):
    """{dateiname: sha256} aus der SHA256SUMS einer NG-Veröffentlichung."""
    a = next((a for a in rel.get("assets", []) if a["name"] == "SHA256SUMS"), None)
    if not a:
        return {}
    sums = {}
    for line in fetch(a["browser_download_url"]).decode("utf-8", "replace").splitlines():
        m = re.match(r"([0-9a-f]{64})\s+\*?(\S+)", line.strip())
        if m:
            sums[m.group(2)] = m.group(1)
    return sums


def ng_versions_in(data):
    """Fassungen von AMPR EMU NG in einer Datei: als Klartext und in eingebetteten zstd-Rahmen (Dump Forge packt seine NG)."""
    found = set(m.group(1).decode() for m in VER_RX.finditer(data))
    try:
        import zstandard
    except ImportError:
        return found, False
    magic = b"\x28\xb5\x2f\xfd"
    at = data.find(magic)
    while at >= 0:
        try:
            out = zstandard.ZstdDecompressor().decompressobj().decompress(data[at:at + 4 * 1024 * 1024])
            if out[:4] == SELF_MAGIC or b"AMPRZPK1" in out:
                found |= set(m.group(1).decode() for m in VER_RX.finditer(out))
        except Exception:
            pass
        at = data.find(magic, at + 4)
    return found, True


# ------------------------------------------------------------------------------------------------------------------ check

def read_zst(path):
    import zstandard
    with open(path, "rb") as f:
        return zstandard.ZstdDecompressor().decompressobj().decompress(f.read())


def check(args):
    rows, todo = [], []
    ng_rel = releases(NG_REPO)
    df_rel = releases(DF_REPO)
    kr_rel = releases(KR_REPO)
    ng_new = vt(ng_rel[0]["tag_name"]) if ng_rel else ()
    df_new = vt(df_rel[0]["tag_name"]) if df_rel else ()
    kr_new = vt(kr_rel[0]["tag_name"]) if kr_rel else ()

    if not ng_new or not df_new or not kr_new:
        todo.append("Eine Veröffentlichungsliste auf GitHub war leer oder nicht lesbar: später noch einmal prüfen.")

    # NG files of the app
    app_ng = sorted({vt(m.group(1)) for f in glob.glob(os.path.join(ROOT, "third_party", "ampr_emu", "libSceAmpr.sprx-*-ng"))
                     for m in [re.search(r"sprx-([\d.]+)-ng$", f)] if m}, reverse=True)
    rows.append(("AMPR EMU NG in der App", ", ".join(vs(v) for v in app_ng) or "?", vs(ng_new)))
    if ng_new and (not app_ng or app_ng[0] < ng_new):
        todo.append("AMPR EMU NG %s in die App einarbeiten (Skill upstream-update, Eintrag ampr-emu-ng; Liste in ampr-ng-aktuell)." % vs(ng_new))

    # Dump Forge embedded in the app
    mk = open(os.path.join(ROOT, "Makefile"), encoding="utf-8").read()
    m = re.search(r"^DF_ZST\s*:=\s*(\S+)", mk, re.M)
    df_zst = os.path.join(ROOT, m.group(1)) if m else ""
    m = re.search(r"ps5-dump-forge-([\d.]+)-ps5\.elf\.zst", df_zst)
    df_have = vt(m.group(1)) if m else ()
    rows.append(("Dump Forge in der App", vs(df_have) or "?", vs(df_new)))
    if df_new and df_have and df_have < df_new:
        todo.append("Dump Forge %s: Zweig neu aufsetzen und bauen (Skill upstream-update, Eintrag dump-forge), danach swap." % vs(df_new))
    df_ng = set()
    if df_zst and os.path.exists(df_zst):
        try:
            df_ng, _ = ng_versions_in(read_zst(df_zst))
        except ImportError:
            df_ng = {"? (python -m pip install --user zstandard)"}
    best = max((vt(v) for v in df_ng if vt(v)), default=())
    rows.append(("AMPR EMU NG im Dump Forge der App", ", ".join(sorted(df_ng)) or "?", vs(ng_new)))
    if not best:
        todo.append("Die NG im Dump Forge der App ist nicht lesbar (Rahmen fehlt, kein NG-Rahmen darin oder Modul zstandard fehlt): von Hand prüfen.")
    elif ng_new and best < ng_new:
        todo.append("Dump Forge der App bringt NG %s mit: swap auf %s, dann neu bauen." % (vs(best), vs(ng_new)))

    # the fork branch
    if args.fork:
        try:
            fv = vt(open(os.path.join(args.fork, "vendor", "ampr-emu-ng", "VERSION"), encoding="utf-8").read())
        except OSError:
            fv = ()
        rows.append(("AMPR EMU NG im Zweig (--fork)", vs(fv) or "?", vs(ng_new)))
        if not fv:
            todo.append("Im Zweig (--fork) ist vendor/ampr-emu-ng/VERSION nicht lesbar: Pfad prüfen.")
        elif ng_new and fv < ng_new:
            todo.append("Zweig des eigenen Baus: swap auf NG %s." % vs(ng_new))
        readme = os.path.join(args.fork, "vendor", "ampr-emu-ng", "README.md")
        if os.path.exists(readme) and "TODO(ng-notes)" in open(readme, encoding="utf-8").read():
            todo.append("vendor/ampr-emu-ng/README.md im Zweig: Absatz TODO(ng-notes) noch schreiben.")

    # Kraken Mount
    kr_files = sorted((f for f in glob.glob(os.path.join(ROOT, "third_party", "kraken_mount", "kraken-mount_v*.elf"))
                       if re.search(r"_v(\d+(?:\.\d+)+)\.elf$", f)),
                      key=lambda f: vt(re.search(r"_v([\d.]+)\.elf$", f).group(1)))
    kr_have = vt(re.search(r"_v([\d.]+)\.elf$", kr_files[-1]).group(1)) if kr_files else ()
    rows.append(("Kraken Mount in der App", vs(kr_have) or "?", vs(kr_new)))
    if kr_new and kr_have and kr_have < kr_new:
        todo.append("Kraken Mount %s einarbeiten (Skill upstream-update, Eintrag kraken-mount)." % vs(kr_new))
    if kr_files:
        kr_ng, _ = ng_versions_in(open(kr_files[-1], "rb").read())
        rows.append(("AMPR EMU NG in Kraken Mount (eigene)", ", ".join(sorted(kr_ng)) or "nicht lesbar", "-"))
    seed = open(os.path.join(ROOT, "src", "kraken.c"), encoding="utf-8").read()
    ok = "seed_ampr();" in seed and "ps5tm_amprlib_ng_data" in seed
    rows.append(("Kraken Mount bekommt die NG der App", "ja (seed_ampr)" if ok else "NEIN", vs(app_ng[0]) if app_ng else "?"))
    if not ok:
        todo.append("src/kraken.c: seed_ampr gibt Kraken Mount nicht mehr die neueste NG der App - prüfen.")

    if args.json:
        print(json.dumps({"rows": rows, "todo": todo}, ensure_ascii=False, indent=1))
    else:
        w = max(len(r[0]) for r in rows)
        for r in rows:
            print("%-*s  %-24s neueste: %s" % (w, r[0], r[1], r[2]))
        print()
        print("\n".join("- " + t for t in todo) if todo else "Alles aktuell.")
    return 1 if todo else 0


# ------------------------------------------------------------------------------------------------------------------- swap

def sub1(text, old, new, what):
    n = text.count(old)
    if n != 1:
        raise SystemExit("%s: %r kommt %d-mal vor, erwartet einmal" % (what, old[:80], n))
    return text.replace(old, new)


def rx1(text, rx, repl, what, flags=0):
    out, n = re.subn(rx, repl, text, count=1, flags=flags)
    if n != 1:
        raise SystemExit("%s: Muster %r nicht gefunden" % (what, rx[:80]))
    return out


class Staged:
    """Alle Änderungen erst im Speicher; geschrieben wird erst, wenn jeder Schritt gelungen ist (runtime.rs zuletzt: an ihm erkennt
    ein zweiter Lauf, dass die NG eingesetzt ist)."""

    def __init__(self, root):
        self.root, self.files, self.order, self.removed = root, {}, [], []

    def text(self, path):
        if path in self.files:
            v = self.files[path]
            return v if isinstance(v, str) else v.decode("utf-8")
        return open(path, encoding="utf-8", newline="").read()

    def put(self, path, data):
        if path not in self.files:
            self.order.append(path)
        self.files[path] = data

    def edit(self, path, fn):
        s = self.text(path)
        t = fn(s)
        if t != s:
            self.put(path, t)
            return True
        return False

    def commit(self, last):
        for path in sorted(self.order, key=lambda q: q == last):
            v = self.files[path]
            if isinstance(v, str):
                open(path, "w", encoding="utf-8", newline="").write(v)
            else:
                open(path, "wb").write(v)
        for rel in self.removed:
            if git(self.root, "ls-files", rel):
                git(self.root, "rm", "-q", "--cached", rel)
            full = os.path.join(self.root, rel)
            if os.path.exists(full):
                os.remove(full)


def git(cwd, *a, capture=True):
    r = subprocess.run(["git", *a], cwd=cwd, capture_output=capture, text=True)
    if r.returncode:
        raise SystemExit("git %s: %s" % (" ".join(a), (r.stderr or "").strip()))
    return (r.stdout or "").strip()


def unified(before, after, rel, tmp):
    """Patch im Format von git diff für vendor/patches (Pfad relativ zu vendor/)."""
    a, b = os.path.join(tmp, "before"), os.path.join(tmp, "after")
    open(a, "w", encoding="utf-8", newline="").write(before)
    open(b, "w", encoding="utf-8", newline="").write(after)
    r = subprocess.run(["git", "diff", "--no-index", "--", a, b], capture_output=True, text=True, encoding="utf-8")
    if r.returncode not in (0, 1) or not r.stdout:
        raise SystemExit("git diff --no-index für %s fehlgeschlagen: %s" % (rel, (r.stderr or "").strip()))
    d = r.stdout
    d = re.sub(r"^diff --git .*$", "diff --git a/%s b/%s" % (rel, rel), d, count=1, flags=re.M)
    d = re.sub(r"^--- .*$", "--- a/%s" % rel, d, count=1, flags=re.M)
    d = re.sub(r"^\+\+\+ .*$", "+++ b/%s" % rel, d, count=1, flags=re.M)
    return d


def swap(args):
    fork = os.path.abspath(os.path.expanduser(args.fork))
    vend = os.path.join(fork, "vendor", "ampr-emu-ng")
    rt = os.path.join(fork, "crates", "ps5-dump-forge-lz4", "src", "runtime.rs")
    ngrs = os.path.join(fork, "vendor", "ps5upload-fpkg", "src", "ampr_pack", "ng.rs")
    ngreadme = os.path.join(vend, "README.md")
    for p in (vend, rt, ngrs, ngreadme):
        if not os.path.exists(p):
            raise SystemExit("nicht gefunden: %s (ist --fork der Klon des Dump-Forge-Zweigs?)" % p)

    rels = releases(NG_REPO)
    if args.version:
        target = next((r for r in rels if vt(r["tag_name"]) == vt(args.version)), None)
        if not target:
            raise SystemExit("keine Veröffentlichung %s von %s" % (args.version, NG_REPO))
    else:
        target = rels[0]
    new = vt(target["tag_name"])
    src = open(rt, encoding="utf-8").read()
    old = vt(re.search(r'pub const NG_VERSION: &str = "([\d.]+)";', src).group(1))
    old_sha = re.search(r'^const ZSTD_SHA256: &str =\s*"([0-9a-f]{64})";', src, re.M).group(1)
    old_size = int(re.search(r"assert_eq!\(zstd\(\)\.len\(\), (\d+)\);", src).group(1))
    N = vs(new)
    if old == new:
        missing = []
        if '"%s"' % N not in open(ngrs, encoding="utf-8").read():
            missing.append("NG_RELEASES in vendor/ps5upload-fpkg/src/ampr_pack/ng.rs nennt %s nicht" % N)
        r = open(ngreadme, encoding="utf-8").read()
        if "# ampr-emu-ng v%s " % N not in r:
            missing.append("vendor/ampr-emu-ng/README.md nennt v%s nicht" % N)
        if "TODO(ng-notes)" in r:
            missing.append("vendor/ampr-emu-ng/README.md: Absatz TODO(ng-notes) noch schreiben")
        try:
            v = open(os.path.join(vend, "VERSION"), encoding="utf-8").read().strip()
        except OSError:
            v = ""
        if v != "v%s" % N:
            missing.append("vendor/ampr-emu-ng/VERSION ist %r, erwartet v%s" % (v, N))
        if missing:
            print("runtime.rs nennt schon %s, aber unvollständig:\n  %s" % (N, "\n  ".join(missing)))
            return 1
        print("Der Zweig bringt schon AMPR EMU NG %s mit: nichts zu tun." % N)
        return 0
    if old > new and not args.force:
        print("Der Zweig bringt schon eine neuere NG mit (%s > %s): nichts geändert (--force zum Zurückstellen)." % (vs(old), N))
        return 0
    O = vs(old)
    print("AMPR EMU NG im Zweig: %s -> %s" % (O, N))

    # every release up to the target with its sprx hash and size (for the pins); the target's files
    known = []
    for r in rels:
        if vt(r["tag_name"]) > new:
            continue
        sums = ng_release_sums(r)
        a = next((a for a in r.get("assets", []) if a["name"] == "libSceAmpr.sprx"), None)
        if "libSceAmpr.sprx" in sums and a:
            known.append((vt(r["tag_name"]), sums["libSceAmpr.sprx"], a["size"], r))
    tgt = next((k for k in known if k[0] == new), None)
    if not tgt:
        raise SystemExit("v%s: keine libSceAmpr.sprx mit Zeile in SHA256SUMS" % N)
    _, new_sha, new_size, _ = tgt

    tmp = tempfile.mkdtemp(prefix="ng-%s-" % N)
    try:
        return swap_into(args, fork, vend, rt, ngrs, ngreadme, target, known, old, new, O, N, old_sha, old_size, new_sha, new_size, tmp)
    finally:
        shutil.rmtree(tmp, ignore_errors=True)


def swap_into(args, fork, vend, rt, ngrs, ngreadme, target, known, old, new, O, N, old_sha, old_size, new_sha, new_size, tmp):
    st = Staged(fork)
    bin_ = fetch(next(a["browser_download_url"] for a in target["assets"] if a["name"] == "libSceAmpr.sprx"))
    sums_raw = fetch(next(a["browser_download_url"] for a in target["assets"] if a["name"] == "SHA256SUMS"))
    if hashlib.sha256(bin_).hexdigest() != new_sha or len(bin_) != new_size:
        raise SystemExit("libSceAmpr.sprx %s: Prüfsumme oder Größe passt nicht zur SHA256SUMS" % N)
    if bin_[:4] != SELF_MAGIC or ("ampr-emu-ng %s" % N).encode() not in bin_ or b"AMPRZPK1" not in bin_:
        raise SystemExit("libSceAmpr.sprx %s: SELF-Kopf, Kennung 'ampr-emu-ng %s' oder AMPRZPK1 fehlt" % (N, N))

    # source archive of the tag
    ngsrc = os.path.abspath(os.path.expanduser(args.ng_src))
    if not os.path.isdir(os.path.join(ngsrc, ".git")):
        git(os.path.dirname(ngsrc), "clone", "--quiet", "https://github.com/%s.git" % NG_REPO, ngsrc)
    git(ngsrc, "fetch", "--quiet", "--tags", "--force")
    commit = git(ngsrc, "rev-parse", "v%s^{commit}" % N)
    oc = git(ngsrc, "rev-parse", "--short=7", "v%s^{commit}" % O)
    ncommits = int(git(ngsrc, "rev-list", "--count", "v%s..v%s" % (O, N)))
    tar_name = "ampr-emu-ng-%s-src.tar.gz" % N
    tar = os.path.join(tmp, tar_name)
    with open(tar, "wb") as f:
        p1 = subprocess.Popen(["git", "archive", "--prefix=ampr-emu-ng-%s/" % N, "v%s" % N], cwd=ngsrc, stdout=subprocess.PIPE)
        p2 = subprocess.run(["gzip", "-n", "-9"], stdin=p1.stdout, stdout=f)
        p1.stdout.close()
        if p1.wait() or p2.returncode:
            raise SystemExit("git archive v%s fehlgeschlagen" % N)
    tar_b = open(tar, "rb").read()
    ver_b = ("v%s" % N).encode()
    h = lambda b: hashlib.sha256(b).hexdigest()  # noqa: E731

    # vendor files (staged)
    st.put(os.path.join(vend, "libSceAmpr.sprx"), bin_)
    st.put(os.path.join(vend, "SHA256SUMS"), sums_raw)
    st.put(os.path.join(vend, "VERSION"), ver_b)
    st.put(os.path.join(vend, tar_name), tar_b)
    for f in glob.glob(os.path.join(vend, "ampr-emu-ng-*-src.tar.gz")):
        if os.path.basename(f) != tar_name:
            st.removed.append(os.path.relpath(f, fork).replace(os.sep, "/"))

    # runtime.rs: version, hash, size; the replaced release and any between stay pinned
    def pin_name(v):
        return "V%s_ZSTD_SHA256" % "".join(str(x) for x in v)

    def fix_rt(s):
        s = s.replace("ampr-emu-ng v%s" % O, "ampr-emu-ng v%s" % N)
        s = sub1(s, 'pub const NG_VERSION: &str = "%s";' % O, 'pub const NG_VERSION: &str = "%s";' % N, "runtime.rs")
        s = rx1(s, r'(^const ZSTD_SHA256: &str =\s*")%s(";)' % old_sha, r"\g<1>%s\g<2>" % new_sha, "runtime.rs", re.M)
        s = sub1(s, "assert_eq!(zstd().len(), %d);" % old_size, "assert_eq!(zstd().len(), %d);" % new_size, "runtime.rs")
        add = [k for k in known if k[0] < new and k[1] not in s]
        for v, hh, size, _ in sorted(add, key=lambda k: k[0]):           # oldest first: each goes on top
            name = pin_name(v)
            if re.search(r"\bconst %s\b" % name, s):
                raise SystemExit("runtime.rs: %s gibt es schon mit anderem Wert" % name)
            s = rx1(s, r"^(const V\d+_ZSTD_SHA256: &str)", 'const %s: &str = "%s";\n\\1' % (name, hh), "runtime.rs (pin)", re.M)
            s = rx1(s, r"(\bZSTD_SHA256\s*\|)", r"\1 %s |" % name, "runtime.rs (by_hash)")
            s = rx1(s, r"^(\s*)(assert_eq!\(by_hash\(V\d+_ZSTD_SHA256)", r'\g<1>assert_eq!(by_hash(%s, b"x"), RuntimeKind::Zstd);\n\1\2' % name,
                    "runtime.rs (test)", re.M)
        return s
    st.edit(rt, fix_rt)

    # ng.rs: every release by its hash, newest first (vendor patch)
    before_ng = st.text(ngrs)

    def fix_ng(s):
        m = re.search(r"pub const NG_RELEASES: \[\(&str, &str\); \d+\] = \[\r?\n(.*?)\r?\n\];", s, re.S)
        if not m:
            raise SystemExit("ng.rs: NG_RELEASES nicht gefunden (Aufbau geändert?)")
        have = {v: hh for v, hh in re.findall(r'\(\s*"([\d.]+)",\s*"([0-9a-f]{64})",?\s*\)', m.group(1))}
        for v, hh, _, _ in known:
            have.setdefault(vs(v), hh)
        items = sorted(have.items(), key=lambda kv: vt(kv[0]), reverse=True)
        body = "".join('    (\n        "%s",\n        "%s",\n    ),\n' % kv for kv in items)
        return s[:m.start()] + "pub const NG_RELEASES: [(&str, &str); %d] = [\n%s];" % (len(items), body) + s[m.end():]
    pname = None
    if st.edit(ngrs, fix_ng):
        pdir = os.path.join(fork, "vendor", "patches")
        nums = [int(os.path.basename(p)[:4]) for p in glob.glob(os.path.join(pdir, "[0-9][0-9][0-9][0-9]-*.patch"))]
        pname = "%04d-ng-releases-%s.patch" % (max(nums, default=0) + 1, N)
        st.put(os.path.join(pdir, pname), unified(before_ng, st.text(ngrs), "ps5upload-fpkg/src/ampr_pack/ng.rs", tmp))
        row = ("| `%s` | `ampr_pack::ng::NG_RELEASES` knows every ampr-emu-ng release up to %s by the SHA-256 GitHub publishes for its "
               "`libSceAmpr.sprx`: a game packed with one of them is named with its version. Comes with the bundled runtime %s "
               "(`vendor/ampr-emu-ng/`). |" % (pname, N, N))

        def fix_vreadme(s):
            rows = list(re.finditer(r"^\| `\d{4}-[^`]+\.patch` \|.*$", s, re.M))
            if not rows:
                raise SystemExit("vendor/README.md: keine Patch-Tabelle")
            at = rows[-1].end()
            s = s[:at] + "\n" + row + s[at:]
            return s.replace("ampr-emu-ng v%s release files" % O, "ampr-emu-ng v%s release files" % N)
        st.edit(os.path.join(fork, "vendor", "README.md"), fix_vreadme)

    # vendor/ampr-emu-ng/README.md
    date = (target.get("published_at") or "")[:10]

    def fix_ngreadme(s):
        s = s.replace("# ampr-emu-ng v%s (release binary and source)" % O, "# ampr-emu-ng v%s (release binary and source)" % N)
        s = s.replace("The unmodified v%s release" % O, "The unmodified v%s release" % N)
        s = rx1(s, r"^\| Release \| .*$", "| Release | https://github.com/%s/releases/tag/v%s (published %s) |" % (NG_REPO, N, date), "NG-README", re.M)
        s = rx1(s, r"^\| Tag \| .*$", "| Tag | `v%s` (commit `%s`) |" % (N, commit), "NG-README", re.M)
        s = rx1(s, r"^\| `libSceAmpr\.sprx` \| .*$", "| `libSceAmpr.sprx` | `libSceAmpr.sprx` (release build) | %d | `%s` |" % (new_size, new_sha), "NG-README", re.M)
        s = rx1(s, r"^\| `SHA256SUMS` \| .*$", "| `SHA256SUMS` | `SHA256SUMS` | %d | `%s` |" % (len(sums_raw), h(sums_raw)), "NG-README", re.M)
        s = rx1(s, r"^\| `VERSION` \| .*$", "| `VERSION` | `VERSION` (`v%s`, no newline) | %d | `%s` |" % (N, len(ver_b), h(ver_b)), "NG-README", re.M)
        s = rx1(s, r"^\| `ampr-emu-ng-[\d.]+-src\.tar\.gz` \| .*$",
                "| `%s` | `git archive --prefix=ampr-emu-ng-%s/ v%s`, `gzip -n -9` | %d | `%s` |" % (tar_name, N, N, len(tar_b), h(tar_b)), "NG-README", re.M)
        for a, b in (("`ampr-emu-ng %s`" % O, "`ampr-emu-ng %s`" % N), ("git archive v%s`" % O, "git archive v%s`" % N),
                     ("`ampr-emu-ng-%s-src.tar.gz` is the `v%s` tag" % (O, O), "`%s` is the `v%s` tag" % (tar_name, N))):
            s = s.replace(a, b)
        s = re.sub(r"Changes since (v[\d.]+), the build Forge embedded before \(`git log (v[\d.]+)\.\.v%s`" % re.escape(O),
                   r"Changes from \1 to v%s (`git log \2..v%s`" % (O, O), s, count=1)
        para = ("Changes since v%s, the build Forge embedded before (`git log v%s..v%s`, %d commits): TODO(ng-notes): what changed, "
                "from the release notes of every release since v%s and the diff (pack formats, index view and index ledger, "
                "dependencies); no game names.\n\n" % (O, O, N, ncommits, O))
        s = rx1(s, r"^Changes from v", para + "Changes from v", "NG-README (changes)", re.M)
        pins = ""
        for v, hh, size, _ in sorted((k for k in known if k[0] < new and k[1] not in s), key=lambda k: k[0], reverse=True):
            pins += "| `%s` | v%s release (%d bytes)%s | `%s` |\n" % (pin_name(v), vs(v), size,
                                                                     ", embedded before v%s" % N if v == old else "", hh)
        if pins:
            s = rx1(s, r"^(\| `V\d+_ZSTD_SHA256` \|)", pins + r"\1", "NG-README (pins)", re.M)
        return s
    st.edit(ngreadme, fix_ngreadme)

    # README, notices, agent notes (each only if present)
    def opt(name, fn):
        path = os.path.join(fork, name)
        if os.path.exists(path):
            st.edit(path, fn)
    opt("README.md", lambda s: s.replace("(v%s, with its source archive" % O, "(v%s, with its source archive" % N)
        .replace("It also bundles ampr-emu-ng v%s in place of" % O, "It also bundles ampr-emu-ng v%s in place of" % N))
    opt("THIRD-PARTY-NOTICES.md", lambda s: s.replace("ampr-emu-ng v%s release binary" % O, "ampr-emu-ng v%s release binary" % N)
        .replace("ampr-emu-ng-%s-src.tar.gz" % O, tar_name))
    opt("AGENTS.md", lambda s: s.replace("ampr-emu-ng %s" % O, "ampr-emu-ng %s" % N)
        .replace("ampr-emu-ng v%s release (tag commit %s;" % (O, oc), "ampr-emu-ng v%s release (tag commit %s;" % (N, commit[:7]))
        .replace("the v%s release, the one runtime" % O, "the v%s release, the one runtime" % N)
        .replace("libSceAmpr.sprx`, v%s," % O, "libSceAmpr.sprx`, v%s," % N))

    left = []
    for f in ("README.md", "THIRD-PARTY-NOTICES.md", "AGENTS.md", "vendor/README.md"):
        path = os.path.join(fork, f)
        if not os.path.exists(path):
            continue
        for i, line in enumerate(st.text(path).splitlines(), 1):
            if re.search(r"ampr-emu-ng[^|\n]{0,40}\bv?%s\b" % re.escape(O), line) and "in place of" not in line:
                left.append("%s:%d: %s" % (f, i, line.strip()[:160]))

    st.commit(last=rt)                                           # everything above worked: now the files, runtime.rs last
    if pname:
        print("Vendor-Patch: vendor/patches/%s" % pname)
    print("Fertig: libSceAmpr.sprx %s (%d Bytes, %s), Quellarchiv %s (%d Bytes)." % (N, new_size, new_sha[:16], tar_name, len(tar_b)))
    if left:
        print("Von Hand ansehen (nennen noch %s):" % O)
        print("\n".join("  " + x for x in left))
    print("Weiter: cargo fmt --all; cargo test -p ps5-dump-forge-lz4 -p ps5upload-fpkg -p ps5-dump-forge-core;"
          " TODO(ng-notes) in vendor/ampr-emu-ng/README.md schreiben; lokal committen; bash tools/build-dumpforge-own.sh.")
    return 0


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    sp = ap.add_subparsers(dest="cmd", required=True)
    c = sp.add_parser("check")
    c.add_argument("--fork", help="Klon des Dump-Forge-Zweigs (z. B. \\\\wsl.localhost\\<Distribution>\\home\\<name>\\df070)")
    c.add_argument("--json", action="store_true")
    s = sp.add_parser("swap")
    s.add_argument("--fork", required=True)
    s.add_argument("--version", help="vX.Y.Z (Vorgabe: die neueste Veröffentlichung)")
    s.add_argument("--ng-src", default="~/ng-src", help="Klon von ampr-emu-ng für das Quellarchiv (Vorgabe ~/ng-src)")
    s.add_argument("--force", action="store_true", help="auch eine ältere Fassung einsetzen")
    a = ap.parse_args()
    return check(a) if a.cmd == "check" else swap(a)


if __name__ == "__main__":
    sys.exit(main())
