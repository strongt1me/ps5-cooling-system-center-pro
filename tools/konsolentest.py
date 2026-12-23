#!/usr/bin/env python3
"""Ein fester Konsolentest des Konvertierens (15.12.2026): plant, prüft, startet, wartet, prüft das Ergebnis, räumt es weg.

    python tools/konsolentest.py 52 --id CUSA46987 --op ps4pkg [--drive data|usb0|ext1] [--keep] [--timeout 7200] [--dry-run]

Ablauf (immer Art "backup": das Ergebnis liegt in einem Ordner, den weder ShadowMountPlus noch Kraken Mount durchsucht):
  1. Die App antwortet, kein Konvertieren läuft.
  2. Plan des Titels: das Format ist angeboten und nicht gesperrt; Ziel = --drive oder das erste Laufwerk mit Platz, auf dem
     das Ergebnis noch nicht liegt (eine vorhandene Datei wird nie überschrieben).
  3. Zustand der Quelle merken (Größe, bei einer Datei auch die Zeit der letzten Änderung über FTP).
  4. Prüfung vor dem Start (convert/check): kein Fehler.
  5. Start und Warten bis "done" oder "failed" (Fortschritt alle 15 s).
  6. Ergebnis prüfen: Größe über FTP gleich output_bytes, Kopf je Format (FPKG "\\x7fFIH", PS4-Paket "\\x7fCNT" und dazu der
     Trophäen-Eintrag 0x1400, exFAT "EXFAT", ffpkg die UFS2-Kennung); die anderen nur die Größe.
  7. Ergebnis und seine .sha256 über FTP löschen (nur die beiden Dateien, die dieser Lauf geschrieben hat; --keep lässt sie liegen).
  8. Die Quelle ist unverändert; das Protokoll der App hat seit dem Start keine WARN/ERROR-Zeile.

Sicherungen: die Pro (192.168.1.94) wird abgewiesen; die Quelle wird nur gelesen; gelöscht wird nur, was dieser Lauf angelegt hat,
und nur unter dem Zielordner, den der Plan nennt. Nichts wird gesendet. --dry-run hört nach Schritt 4 auf.
Exit: 0 bestanden, 1 durchgefallen, 2 falscher Aufruf oder Vorbedingung nicht erfüllt.
"""
import argparse
import json
import os
import subprocess
import sys
import time
import urllib.error
import urllib.parse
import urllib.request

PRO = "192.168.1.94"
HTTP_PORT = 8086
FTP_PORT = 2121
KEYS = {"exfat": "exfat", "ffpkg": "ffpkg", "ffpfsc": "ffpfsc"}   # sonst: alle Paket-Formate unter "fpkg"


def say(msg):
    print(msg, flush=True)


class Fail(Exception):
    pass


class Console:
    def __init__(self, ip):
        self.ip = ip
        self.base = f"http://{ip}:{HTTP_PORT}"

    def get(self, path, timeout=60):
        return self._req("GET", path, None, timeout)

    def post(self, path, body, timeout=60):
        return self._req("POST", path, body, timeout)

    def _req(self, method, path, body, timeout):
        data = json.dumps(body).encode() if body is not None else None
        req = urllib.request.Request(self.base + path, data=data, method=method,
                                     headers={"Content-Type": "application/json"} if data else {})
        try:
            with urllib.request.urlopen(req, timeout=timeout) as r:
                return r.status, json.loads(r.read().decode("utf-8") or "{}")
        except urllib.error.HTTPError as e:
            try:
                return e.code, json.loads(e.read().decode("utf-8") or "{}")
            except ValueError:
                return e.code, {}

    # FTP über curl (wie tools/deploy.sh; Pythons ftplib blieb am FTP-Dienst der Konsole hängen)
    def _url(self, path):
        return f"ftp://{self.ip}:{FTP_PORT}" + urllib.parse.quote(path)

    def ftp_info(self, path):
        """(Größe, Änderungszeit) oder None, wenn es die Datei nicht gibt."""
        r = subprocess.run(["curl", "-s", "-I", "-m", "30", self._url(path)], capture_output=True, text=True)
        size = mtime = None
        for line in r.stdout.splitlines():
            k, _, v = line.partition(":")
            if k.lower() == "content-length":
                size = int(v.strip())
            elif k.lower() == "last-modified":
                mtime = v.strip()
        return None if size is None else (size, mtime)

    def ftp_read(self, path, off, n):
        r = subprocess.run(["curl", "-s", "-m", "60", "-r", f"{off}-{off + n - 1}", self._url(path)], capture_output=True)
        return r.stdout[:n]

    def ftp_delete(self, path):
        r = subprocess.run(["curl", "-s", "-S", "-m", "60", "-Q", f"*DELE {path}", f"ftp://{self.ip}:{FTP_PORT}/", "-o", os.devnull],
                           capture_output=True, text=True)
        return r.returncode == 0 and self.ftp_info(path) is None


def check_result(con, op, path, size):
    """Kopf des Ergebnisses je Format; wirft Fail."""
    if op.startswith("fpkg"):
        head = con.ftp_read(path, 0, 4)
        if head != b"\x7fFIH":
            raise Fail(f"FPKG-Kopf falsch: {head!r}")
        say("   Kopf: FPKG (7F FIH)")
    elif op.startswith("ps4pkg"):
        head = con.ftp_read(path, 0, 32)
        if head[:4] != b"\x7fCNT":
            raise Fail(f"PS4-Paket-Kopf falsch: {head[:4]!r}")
        count = int.from_bytes(head[0x10:0x14], "big")
        table = int.from_bytes(head[0x18:0x1C], "big")
        if not 0 < count < 10000 or table + count * 32 > size:
            raise Fail(f"PS4-Paket: Eintragstabelle unglaubwürdig (count {count}, Tabelle bei {table})")
        rows = con.ftp_read(path, table, count * 32)
        ids = [int.from_bytes(rows[i:i + 4], "big") for i in range(0, len(rows) - 31, 32)]
        trophy = [i for i in ids if 0x1400 <= i < 0x1500]
        if 0x1400 not in ids:
            raise Fail(f"PS4-Paket ohne Trophäen-Eintrag 0x1400 ({count} Einträge)")
        say(f"   Kopf: PS4-Paket (7F CNT), {count} Einträge, Trophäen-Einträge {len(trophy)}")
    elif op == "exfat":
        head = con.ftp_read(path, 0, 11)
        if head[3:11] != b"EXFAT   ":
            raise Fail(f"exFAT-Kennung fehlt: {head[3:11]!r}")
        say("   Kopf: exFAT")
    elif op == "ffpkg":
        magic = con.ftp_read(path, 65536 + 1372, 4)
        if magic != b"\x19\x01\x54\x19":
            raise Fail(f"UFS2-Kennung fehlt: {magic!r}")
        say("   Kopf: UFS2")
    else:
        say("   Kopf: für dieses Format nicht geprüft, nur die Größe")


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("console", help="IP oder 52")
    ap.add_argument("--id", required=True, help="Titel-ID der Quelle")
    ap.add_argument("--op", required=True, choices=["exfat", "ffpkg", "ffpfsc", "fpkg", "fpkg-bal", "fpkg-min", "fpkg-raw", "ps4pkg", "ps4pkg-bal", "ps4pkg-min", "ps4pkg-raw"])
    ap.add_argument("--drive", help="Laufwerk des Ziels: data (interne SSD), usb0, ext1 …; sonst das erste mit Platz")
    ap.add_argument("--keep", action="store_true", help="Ergebnis nicht löschen")
    ap.add_argument("--timeout", type=int, default=7200, help="Sekunden für den Auftrag (Vorgabe 7200)")
    ap.add_argument("--dry-run", action="store_true", help="nur planen und prüfen, nichts starten")
    a = ap.parse_args()
    if hasattr(sys.stdout, "reconfigure"):
        sys.stdout.reconfigure(encoding="utf-8")
    ip = f"192.168.1.{a.console}" if a.console.isdigit() else a.console
    if ip == PRO:
        say("Die Pro bekommt keine Tests (Regel des Projekts).")
        return 2
    con = Console(ip)
    t0_ms = int(time.time() * 1000)

    # 1
    st, s = con.get("/api/v1/library/convert", 10)
    if st != 200:
        say(f"Die App antwortet nicht auf {ip}:{HTTP_PORT} (HTTP {st}).")
        return 2
    if s.get("active"):
        say(f"Es läuft schon eine Konvertierung ({s.get('title_id')}, {s.get('op')}).")
        return 2
    say(f"1. App auf {ip} antwortet, nichts läuft.")

    # 2
    st, plan = con.get("/api/v1/library/convert/plan?id=" + urllib.parse.quote(a.id), 600)
    if st != 200:
        say(f"Kein Plan für {a.id}: {plan.get('error') or plan.get('message') or st}")
        return 2
    offered = a.op.split("-")[0] if a.op.startswith(("fpkg", "ps4pkg")) else a.op      # der Plan nennt ein Paket ohne seine Stufen
    if offered not in plan.get("ops", []):
        say(f"{a.op} wird für {a.id} nicht angeboten (angeboten: {', '.join(plan.get('ops', []))}).")
        return 2
    why = plan.get("ffpkg_error") if a.op == "ffpkg" else plan.get("fpkg_error") if a.op.startswith(("fpkg", "ps4pkg")) else ""
    if why:
        say(f"{a.op} ist für {a.id} gesperrt: {why}")
        return 2
    key = KEYS.get(a.op, "fpkg")
    target = None
    # nur der letzte Namensteil zählt: "usb0", "/mnt/usb0", "data", "/user" (Git Bash macht aus "/data" sonst "C:/Program Files/Git/data")
    leaf = lambda p: (p or "").replace("\\", "/").rstrip("/").rsplit("/", 1)[-1]
    for d in plan.get("targets", []):
        if a.drive and leaf(a.drive) not in (leaf(d.get("mount")), leaf(d.get("base"))):
            continue
        t = (d.get("backup") or {}).get(key)
        if not t:
            continue
        if t.get("exists"):
            say(f"   {d.get('mount')}: {t.get('path')} gibt es schon, wird nicht überschrieben.")
            continue
        if not t.get("enough_space"):
            say(f"   {d.get('mount')}: zu wenig Platz.")
            continue
        target = (d, t)
        break
    if not target:
        say("Kein passendes Ziel.")
        return 2
    drive, tgt = target
    out_dir = tgt["path"].rsplit("/", 1)[0]            # nur hier wird gelöscht (bei Paketen ein eigener Ordner, nicht "dir")
    say(f"2. Plan: {plan.get('name')} ({a.id}), Ziel {tgt['path']}")

    # 3
    st, orig = con.get("/api/v1/library/orig/plan?id=" + urllib.parse.quote(a.id), 60)
    src = (orig.get("source") or {}) if st == 200 else {}
    src_path = src.get("path") or ""
    src_before = (src.get("size_bytes"), con.ftp_info(src_path) if src.get("kind") == "image" else None)
    say(f"3. Quelle: {src_path or '(unbekannt)'}, {src.get('size_bytes')} Bytes")

    # 4
    body = {"id": a.id, "op": a.op, "target": drive["mount"], "mode": "backup", "name": ""}
    st, chk = con.post("/api/v1/library/convert/check", body, 600)
    for c in chk.get("checks", []):
        if c.get("level") != "ok":
            say(f"   {c.get('level')}: {c.get('text')}" + (f" ({c.get('hint')})" if c.get("hint") else ""))
    if st != 200 or not chk.get("can_start"):
        say("4. Prüfung vor dem Start: Start gesperrt.")
        return 2
    say("4. Prüfung vor dem Start: frei.")
    if a.dry_run:
        say("--dry-run: nichts gestartet.")
        return 0

    failures = []
    result = None
    try:
        # 5
        st, r = con.post("/api/v1/library/convert", dict(body, verify="full"), 120)
        if st != 200:
            raise Fail(f"Start abgelehnt (HTTP {st}): {r.get('message') or r.get('error')}")
        say("5. Gestartet.")
        t_start = time.time()
        last = 0.0
        while True:
            time.sleep(5)
            st, s = con.get("/api/v1/library/convert", 30)
            if st != 200:
                continue
            if s.get("target"):
                result = s["target"]
            if s.get("state") in ("done", "failed"):
                break
            if time.time() - last >= 15:
                last = time.time()
                pre = "check_" if s.get("state") == "verifying" else ""      # die Prüfung zählt für sich
                tot, done = s.get(pre + "total_bytes") or 0, s.get(pre + "done_bytes") or 0
                pct = f"{100 * done / tot:.0f} %" if tot else ""
                say(f"   {s.get('state')} {pct} ({int(time.time() - t_start)} s)")
            if time.time() - t_start > a.timeout:
                con.post("/api/v1/library/convert/cancel", {"queue_id": s.get("queue_id", 0)}, 30)
                raise Fail(f"Zeitgrenze {a.timeout} s überschritten, abgebrochen.")
        if s.get("state") != "done":
            raise Fail(f"Auftrag fehlgeschlagen: {s.get('error')}")
        say(f"   fertig nach {int(time.time() - t_start)} s, {s.get('output_bytes')} Bytes")

        # 6
        info = con.ftp_info(result)
        if not info:
            raise Fail(f"Ergebnis nicht da: {result}")
        if s.get("output_bytes") and info[0] != s["output_bytes"]:
            raise Fail(f"Größe über FTP {info[0]} statt {s['output_bytes']}")
        check_result(con, a.op, result, info[0])
        say("6. Ergebnis geprüft.")
    except Fail as e:
        failures.append(str(e))
        say(f"   FEHLER: {e}")

    # 7
    if result and not a.keep:
        if result.rsplit("/", 1)[0] != out_dir:
            failures.append(f"Ergebnis liegt nicht im Zielordner {out_dir}, nicht gelöscht: {result}")
        else:
            for p in (result, result + ".sha256"):
                if con.ftp_info(p) is None:
                    continue
                if con.ftp_delete(p):
                    say(f"7. Gelöscht: {p}")
                else:
                    failures.append(f"Löschen ging nicht: {p}")
    elif result:
        say(f"7. Behalten (--keep): {result}")

    # 8
    st, orig2 = con.get("/api/v1/library/orig/plan?id=" + urllib.parse.quote(a.id), 60)
    src2 = (orig2.get("source") or {}) if st == 200 else {}
    after = (src2.get("size_bytes"), con.ftp_info(src_path) if src.get("kind") == "image" else None)
    if src2.get("path") != src_path or after != src_before:
        failures.append(f"Quelle verändert: vorher {src_path} {src_before}, nachher {src2.get('path')} {after}")
    else:
        say("8. Quelle unverändert.")
    st, logs = con.get("/api/v1/logs/tail?count=400", 30)
    bad = [e for e in logs.get("entries", []) if e.get("timestamp_ms", 0) >= t0_ms and e.get("level") in ("WARN", "ERROR")]
    for e in bad:
        failures.append(f"Protokoll {e.get('level')} {e.get('code')}: {e.get('message')}")
    if not bad:
        say("   Protokoll seit dem Start: keine WARN/ERROR.")

    if failures:
        say("DURCHGEFALLEN:")
        for f in failures:
            say(f" - {f}")
        return 1
    say("BESTANDEN.")
    return 0


if __name__ == "__main__":
    sys.exit(main())
