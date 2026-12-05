#!/usr/bin/env python3
"""PS5 Cooling & System Center - Pro: how the thresholds of the profile suggestions fit the sessions a console has measured.

    python -X utf8 tools/cooling_thresholds.py <console> [<console> ...]      (console: IP or host, port 8086 unless given)

Reads only (GET /api/v1/status, /api/v1/playtime, /api/v1/cooling/suggestions). For every game it shows the sessions that
count as src/coolsuggest.c counts them (measured, at least 10 minutes, mostly under the automatic mode, no change of setting
during the session, at most 120 days old, the newest 10 under the profile in force, none with a game profile) with the share
of the time above the target, fan jumps per hour and warnings - and what would be suggested under the thresholds in force
and under a few others. The thresholds themselves are constants in src/ps5tm.h (PS5TM_CS_*); this only helps to choose them.
"""
import json
import sys
import time
import urllib.request

MIN_PLAY_S = 600
WINDOW = 10
MAX_AGE_S = 120 * 86400
F_WARN, F_SAFETY, F_RULE, F_MIXED = 2, 1, 8, 16
OVER_CHOICES = (10, 15, 20, 25, 30)
JUMP_CHOICES = (10, 15, 20, 30)
PROFILE_NAMES = ("comfort", "balanced", "cool")          # PS5TM_PROFILE_* in src/ps5tm.h: a session carries the number


def get(base, path):
    with urllib.request.urlopen(base + path, timeout=15) as r:
        return json.loads(r.read().decode("utf-8"))


def profile_name(p):
    """The profile of a session as /api/v1/status names the one in force (the play-time list gives its number)."""
    if isinstance(p, int) and not isinstance(p, bool):
        return PROFILE_NAMES[p] if 0 <= p < len(PROFILE_NAMES) else str(p)
    return p


def usable(s, now):
    if "auto_s" not in s or s.get("play", 0) < MIN_PLAY_S:
        return False
    if min(s.get("auto_s", -1), s.get("over_s", -1), s.get("jumps", -1)) < 0:
        return False
    if s["auto_s"] * 10 < s["play"] * 8 or s.get("flags", 0) & F_MIXED:
        return False
    return not (now and s.get("end", 0) < now - MAX_AGE_S)


def verdict(n, over_pct, jumps_h, warned, over_t, jumps_t, min_n, profile):
    if n < min_n:
        return "sammelt"
    peaks = over_pct >= over_t or warned
    if peaks and profile != "cool":
        return "Kühl"
    if not peaks and jumps_h >= jumps_t and profile != "comfort":
        return "Leise"
    return "-"


def report(host):
    base = "http://%s" % (host if ":" in host else host + ":8086")
    st = get(base, "/api/v1/status")
    profile = st.get("control", {}).get("profile", "?")
    target = st.get("control", {}).get("target_temp_c", "?")
    pt = get(base, "/api/v1/playtime?max=3500")
    cs = get(base, "/api/v1/cooling/suggestions")
    over_t, jumps_t, min_n = cs.get("over_pct", 20), cs.get("jumps_h", 20), cs.get("min_sessions", 3)
    now = pt.get("now") or int(time.time())
    names = pt.get("titles", {})
    sessions = pt.get("sessions", [])                       # newest first
    measured = [s for s in sessions if "auto_s" in s]
    print("== %s: Betriebsart %s, Ziel %s °C, Schwellen: %d Sitzungen, %d %% über dem Ziel, %d Sprünge/h"
          % (host, profile, target, min_n, over_t, jumps_t))
    print("   Sitzungen gespeichert %d, davon gemessen (seit 28.11.2026) %d, zählend %d"
          % (len(sessions), len(measured), sum(1 for s in measured if usable(s, now))))
    rows = []
    for gid in dict.fromkeys(s["id"] for s in measured):
        win = [s for s in measured if s["id"] == gid and usable(s, now) and not s.get("flags", 0) & F_RULE
               and profile_name(s.get("profile")) == profile][:WINDOW]
        if not win:
            continue
        auto = sum(s["auto_s"] for s in win)
        over_pct = 100.0 * sum(s["over_s"] for s in win) / auto if auto else 0.0
        jumps_h = 3600.0 * sum(s["jumps"] for s in win) / auto if auto else 0.0
        warned = any(s.get("flags", 0) & (F_WARN | F_SAFETY) for s in win)
        rows.append((gid, names.get(gid, gid), len(win), auto / 60.0, over_pct, jumps_h, warned))
    if not rows:
        print("   Noch keine zählende Sitzung unter dem geltenden Profil: erst spielen (3 Sitzungen ab 10 Minuten je Spiel, in der"
              " Automatik).")
        return
    print("   %-28s %3s %7s %8s %8s %5s  %-8s" % ("Spiel", "n", "Min.", "über %", "Spr./h", "Warn", "Vorschlag"))
    for gid, name, n, minutes, over_pct, jumps_h, warned in sorted(rows, key=lambda r: -r[4]):
        v = verdict(n, over_pct, jumps_h, warned, over_t, jumps_t, min_n, profile)
        print("   %-28s %3d %7.0f %8.1f %8.1f %5s  %-8s" % (name[:28], n, minutes, over_pct, jumps_h, "ja" if warned else "",
                                                          v))
    print("   Wie viele Spiele einen Vorschlag bekämen (Zeilen: % über dem Ziel, Spalten: Sprünge/h):")
    print("   %10s" % "" + "".join("%8d" % j for j in JUMP_CHOICES))
    for o in OVER_CHOICES:
        cells = []
        for j in JUMP_CHOICES:
            vs = [verdict(n, op, jh, w, o, j, min_n, profile) for _, _, n, _, op, jh, w in rows]
            cells.append("%d K/%d L" % (vs.count("Kühl"), vs.count("Leise")))
        print("   %8d %%" % o + "".join("%8s" % c for c in cells) + ("   <- jetzt" if o == over_t else ""))


def main():
    if len(sys.argv) < 2:
        print(__doc__)
        return 2
    for host in sys.argv[1:]:
        try:
            report(host)
        except Exception as e:                              # one console off must not hide the other
            print("== %s: nicht erreichbar (%s)" % (host, e))
    return 0


if __name__ == "__main__":
    sys.exit(main())
