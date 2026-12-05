#!/usr/bin/env python3
"""PS5 Cooling & System Center - Pro: the thresholds of the profile suggestions, tried on simulated sessions.

    python3 tools/cooling_thresholds_sim.py [--seeds N] [--alles] [--csv FILE]        (Linux or WSL: gcc, as test/sim/run.sh)

tools/cooling_thresholds.py reads the sessions a console has measured. Where those say nothing (a console whose games stay
below the target has zero seconds above it and zero fan jumps in every session), this asks the fan simulation instead
(test/sim/fansim.c: the real regulation of src/fan.c against a model of the console): a game of 24 minutes for every
combination of a load shape (steady, spikes, waves, scenes), a power (70 to 115 W), a target (62 to 91 °C), a profile and a
console (the Pro's minimum speeds, the Slim's), N times each with other sensor noise. Every run is counted as
src/playtime.c counts a session (seconds with the regulated temperature 1 K or more above the target in force, fan moves
of PS5TM_PT_JUMP_PCT points) and judged as src/coolsuggest.c judges a game.

It then shows, for a row of thresholds, how many games would get a suggestion and in how many of them the suggested
profile does what the suggestion promises - measured in the same model with that profile. The thresholds themselves are
PS5TM_CS_OVER_PCT and PS5TM_CS_JUMPS_H in src/ps5tm.h; this only helps to choose them. It is a model: what it cannot show
is how real games load a real console.
"""
import argparse
import csv
import os
import re
import statistics
import subprocess
import sys
import tempfile

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
KINDS = (("step", "gleichmäßig"), ("spiky", "Spitzen"), ("wavy", "Wellen"), ("scenes", "Szenen"))
POWERS = (70, 85, 100, 115)
TARGETS = (62, 68, 72, 77, 85, 91)
PROFILES = (("c", "Leise"), ("b", "Ausgewogen"), ("k", "Kühl"))
MODELS = (("p", "Pro"), ("s", "Slim"))
T1 = 60                # the game comes to the front (fansim.c, generated scenarios)
DUR = 1500
SETTLE = 3             # PT_SETTLE_PASSES in src/playtime.c
OVER_CHOICES = (5, 10, 15, 20, 25, 30, 40, 50, 60)
JUMP_CHOICES = (5, 10, 15, 20, 30, 40, 60, 80)
HELP_POINTS = 10       # "Kühl helps": this many points less of the time above the target
NOUSE_POINTS = 5       # "Kühl does not help": fewer than this


def constant(name, default):
    try:
        text = open(os.path.join(ROOT, "src", "ps5tm.h"), encoding="utf-8", errors="replace").read()
        m = re.search(r"#define\s+%s\s+(\d+)" % name, text)
        return int(m.group(1)) if m else default
    except OSError:
        return default


def build():
    out = os.environ.get("SIMOUT") or os.path.expanduser("~/.cache/ps5tm-fansim")
    r = subprocess.run(["sh", os.path.join(ROOT, "test", "sim", "run.sh"), "idle_t66"], stdout=subprocess.PIPE,
                       stderr=subprocess.STDOUT, text=True)
    exe = os.path.join(out, "fansim")
    if r.returncode != 0 or not os.path.exists(exe):
        sys.exit("Die Simulation ließ sich nicht bauen (test/sim/run.sh):\n" + r.stdout[-2000:])
    return exe


def measure(trace, jump_pct):
    """One session, as add_measure() in src/playtime.c counts it."""
    auto = over = jumps = 0
    level, cand, cand_n, flagged = -1, None, 0, 0
    duty_sum = 0
    for r in csv.DictReader(open(trace, encoding="utf-8")):
        if int(r["t"]) < T1:
            continue
        auto += 1
        etgt, duty = int(r["etgt"]), int(r["duty"])
        duty_sum += duty
        if cand == etgt:
            cand_n = min(cand_n + 1, SETTLE)
        else:
            cand, cand_n = etgt, 1
        if cand_n < SETTLE:
            level = duty
            continue
        if round(float(r["avg"]) * 10) >= (etgt + 1) * 10:
            over += 1
        if level < 0:
            level = duty
        elif duty >= level + jump_pct or duty <= level - jump_pct:
            jumps += 1
            level = duty
        flagged |= int(r["warn"]) | int(r["safety"])
    return {"over": 100.0 * over / auto, "jumps": 3600.0 * jumps / auto, "warn": bool(flagged), "duty": duty_sum / auto}


def run_all(exe, seeds, jump_pct):
    res = {}
    total = len(KINDS) * len(POWERS) * len(TARGETS) * len(PROFILES) * len(MODELS) * seeds
    done = 0
    with tempfile.TemporaryDirectory() as tmp:
        trace = os.path.join(tmp, "trace.csv")
        for kind, _ in KINDS:
            for model, _ in MODELS:
                for pg in POWERS:
                    for tg in TARGETS:
                        for prof, _ in PROFILES:
                            runs = []
                            for seed in range(1, seeds + 1):
                                env = dict(os.environ, SIMPG=str(pg), SIMDUR=str(DUR), SIMTRACE=trace)
                                env.pop("SIMPL", None)
                                env.pop("SIMV", None)
                                name = "gen:%s:%d:%s:%d:0:%s" % (kind, tg, prof, seed, model)
                                if os.path.exists(trace):
                                    os.unlink(trace)
                                subprocess.run([exe, name], env=env, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL,
                                               timeout=120)
                                if not os.path.exists(trace):
                                    sys.exit("Lauf ohne Ergebnis: " + name)
                                runs.append(measure(trace, jump_pct))
                                done += 1
                            res[(kind, model, pg, tg, prof)] = {
                                "over": statistics.mean(x["over"] for x in runs),
                                "jumps": statistics.mean(x["jumps"] for x in runs),
                                "duty": statistics.mean(x["duty"] for x in runs),
                                "warn": any(x["warn"] for x in runs)}
                if sys.stderr.isatty():
                    sys.stderr.write("\r%d von %d Läufen" % (done, total))
    if sys.stderr.isatty():
        sys.stderr.write("\n")
    return res


def main():
    ap = argparse.ArgumentParser(description="Schwellen der Profilvorschläge an simulierten Sitzungen prüfen")
    ap.add_argument("--seeds", type=int, default=3, help="Läufe je Fall mit anderem Sensorrauschen (Vorgabe 3)")
    ap.add_argument("--alles", action="store_true", help="auch die Tabelle aller Fälle zeigen")
    ap.add_argument("--csv", help="die Werte aller Fälle zusätzlich in diese Datei schreiben")
    a = ap.parse_args()
    over_t = constant("PS5TM_CS_OVER_PCT", 20)
    jumps_t = constant("PS5TM_CS_JUMPS_H", 20)
    jump_pct = constant("PS5TM_PT_JUMP_PCT", 10)

    res = run_all(build(), max(1, a.seeds), jump_pct)
    cases = sorted({k[:4] for k in res})

    def v(case, prof):
        return res[case + (prof,)]

    if a.csv:
        with open(a.csv, "w", encoding="utf-8", newline="") as f:
            w = csv.writer(f)
            w.writerow(["last", "konsole", "watt", "ziel", "profil", "ueber_ziel_pct", "spruenge_h", "luefter_pct", "warnung"])
            for (kind, model, pg, tg, prof), x in sorted(res.items()):
                w.writerow([kind, model, pg, tg, prof, "%.1f" % x["over"], "%.1f" % x["jumps"], "%.0f" % x["duty"], int(x["warn"])])

    regulated = [c for c in cases if any(v(c, p)["over"] > 0 or v(c, p)["jumps"] > 0 for p, _ in PROFILES)]
    print("Simulierte Spiele: %d Fälle (Last × Leistung × Ziel × Konsole), je Profil %d Sitzungen von %d Minuten."
          % (len(cases), max(1, a.seeds), (DUR - T1) // 60))
    print("In %d Fällen bleibt das Spiel unter dem Ziel (0 %% über dem Ziel, 0 Sprünge in jedem Profil), in %d regelt der Lüfter."
          % (len(cases) - len(regulated), len(regulated)))
    print("Schwellen jetzt: %d %% der Zeit über dem Ziel, %d Sprünge/h (ein Sprung = %d Punkte)." % (over_t, jumps_t, jump_pct))

    if a.alles:
        print()
        print("Je Fall: %% über dem Ziel / Sprünge je h / mittlerer Lüfter %%, W = Warnung oder Notbetrieb in einem Lauf")
        print("   %-28s %-22s %-22s %-22s" % ("", "Leise", "Ausgewogen", "Kühl"))
        for kind, kname in KINDS:
            for model, mname in MODELS:
                print(" %s, %s" % (kname, mname))
                for pg in POWERS:
                    for tg in TARGETS:
                        c = (kind, model, pg, tg)
                        cells = ["%5.1f /%5.1f /%3.0f%s" % (v(c, p)["over"], v(c, p)["jumps"], v(c, p)["duty"],
                                                           "W" if v(c, p)["warn"] else " ") for p, _ in PROFILES]
                        print("   %3d W, Ziel %2d °C:          %s" % (pg, tg, "   ".join(cells)))

    def peaks(c, p, t):
        return v(c, p)["over"] >= t or v(c, p)["warn"]

    print()
    print("Vorschlag „Kühl“ (ab x % der Zeit über dem Ziel, oder nach einer Warnung)")
    print("   hilft = mit Kühl mindestens %d Punkte weniger Zeit über dem Ziel; hilft nicht = weniger als %d Punkte;"
          % (HELP_POINTS, NOUSE_POINTS))
    print("   verpasst = Kühl hülfe, aber kein Vorschlag")
    for cur, cname in PROFILES[:2]:
        would = [c for c in cases if v(c, cur)["over"] - v(c, "k")["over"] >= HELP_POINTS]
        print(" geltendes Profil %s (Kühl hülfe in %d Fällen):" % (cname, len(would)))
        print("   %6s %13s %7s %12s %9s" % ("Schwelle", "vorgeschlagen", "hilft", "hilft nicht", "verpasst"))
        for t in OVER_CHOICES:
            sug = [c for c in cases if peaks(c, cur, t)]
            helps = sum(1 for c in sug if c in would)
            nouse = sum(1 for c in sug if v(c, cur)["over"] - v(c, "k")["over"] < NOUSE_POINTS)
            print("   %6d %% %13d %7d %12d %9d%s" % (t, len(sug), helps, nouse, sum(1 for c in would if c not in sug),
                                                  "   <- jetzt" if t == over_t else ""))

    print()
    print("Vorschlag „Leise“ (ab x Sprüngen je Stunde, nur ohne Spitzen nach der geltenden Schwelle von %d %%)" % over_t)
    print("   hilft = mit Leise höchstens zwei Drittel der Sprünge; mehr = mit Leise mehr Sprünge;")
    print("   danach Spitzen = mit Leise %d %% der Zeit oder mehr über dem Ziel, oder eine Warnung" % over_t)
    for cur, cname in PROFILES[1:]:
        calm = [c for c in cases if not peaks(c, cur, over_t)]
        would = [c for c in calm if v(c, cur)["jumps"] >= JUMP_CHOICES[0] and v(c, "c")["jumps"] <= v(c, cur)["jumps"] * 2 / 3]
        print(" geltendes Profil %s (Leise hülfe in %d Fällen):" % (cname, len(would)))
        print("   %8s %13s %7s %6s %15s %9s" % ("Schwelle", "vorgeschlagen", "hilft", "mehr", "danach Spitzen", "verpasst"))
        for t in JUMP_CHOICES:
            sug = [c for c in calm if v(c, cur)["jumps"] >= t]
            print("   %6d/h %13d %7d %6d %15d %9d%s"
                  % (t, len(sug), sum(1 for c in sug if c in would),
                     sum(1 for c in sug if v(c, "c")["jumps"] > v(c, cur)["jumps"]),
                     sum(1 for c in sug if peaks(c, "c", over_t)), sum(1 for c in would if c not in sug),
                     "   <- jetzt" if t == jumps_t else ""))
    return 0


if __name__ == "__main__":
    sys.exit(main())
