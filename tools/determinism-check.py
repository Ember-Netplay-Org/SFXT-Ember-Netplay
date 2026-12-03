#!/usr/bin/env python3
"""The cross-process determinism check (docs/design/EMBER_DETERMINISM.md section 4): runs reference pairs of the same lab
battle and fails on any Peers-scope or simulation difference between the two runs of a pair (tools/refdiff.py).

Each run is one reference run (synctest depth 0, the frame record on) started by a rig's run script:
  desktop  laptop-setup\\windows\\sfxt-det-run.ps1 run <name> <seconds> PICKS=... STAGE=...   (results in --desktop-runs)
  laptop   ~/sf4/bin/sfxt-det-run.sh run <name> <seconds> PICKS=... STAGE=... over ssh       (results fetched with scp)
A pair is `same` (two desktop runs, one after the other) or `cross` (a desktop and a laptop run, at the same time). The
battle sets are the matchups the property is claimed for (--list). Expected result: every pair "RESULT EQUAL".

Usage: determinism-check.py --out DIR [--sets a,b] [--pairs same,cross] [--repeat N] [--seconds S] [--dry-run]
Exit: 0 every pair equal; 1 a pair differs; 3 a run failed (no result, not comparable); 2 bad usage.
"""
import argparse
import datetime
import os
import pathlib
import shlex
import subprocess
import sys
import threading

HERE = pathlib.Path(__file__).resolve().parent
SETS = {
    "projectiles": ("RYU,GUL,KEN,DSM", "ELV/0"),
    "items": ("CDY,VEG,PCM,CMG", "ELV/0"),
    "tekken": ("KAZ,HEI,MGM,RAV", "ELV/0"),
    "floors": ("RYU,GUL,KEN,DSM", "MSR/0"),
}
DESKTOP_RUN = os.environ.get("DET_DESKTOP_RUN", r"powershell -NoProfile -ExecutionPolicy Bypass -File "
                             r"C:\Users\Kate\Desktop\sf4\laptop-setup\windows\sfxt-det-run.ps1")
DESKTOP_RUNS = os.environ.get("DET_DESKTOP_RUNS", r"D:\sfxt-test\det\runs")
LAPTOP_HOST = os.environ.get("DET_LAPTOP_HOST", "laptop")
LAPTOP_RUN = os.environ.get("DET_LAPTOP_RUN", "~/sf4/bin/sfxt-det-run.sh")
LAPTOP_RUNS = os.environ.get("DET_LAPTOP_RUNS", "sf4/scratch/sfxt/det/runs")


def run_desktop(name, seconds, switches, out):
    cmd = shlex.split(DESKTOP_RUN, posix=False) + ["run", name, str(seconds)] + switches
    text = subprocess.run(cmd, capture_output=True, text=True, errors="replace").stdout
    return finish(name, text, pathlib.Path(DESKTOP_RUNS) / name, out)


def run_laptop(name, seconds, switches, out):
    remote = " ".join([LAPTOP_RUN, "run", name, str(seconds)] + [shlex.quote(s) for s in switches])
    text = subprocess.run(["ssh", LAPTOP_HOST, remote], capture_output=True, text=True, errors="replace").stdout
    subprocess.run(["scp", "-q", "-r", f"{LAPTOP_HOST}:{LAPTOP_RUNS}/{name}", f"{LAPTOP_HOST}:{LAPTOP_RUNS}/{name}.log", str(out)])
    return finish(name, text, out / name, out)


def finish(name, text, folder, out):
    """The run's result line and the folder holding its frame records."""
    done = next((line for line in text.splitlines() if line.startswith("DET RUN DONE")), f"DET RUN DONE {name} (no result line)")
    (out / f"{name}.run.txt").write_text(text, encoding="utf-8")
    return done, folder


def refdiff(a, b, out, label):
    proc = subprocess.run([sys.executable, "-I", str(HERE / "refdiff.py"), str(a), str(b)], capture_output=True, text=True)
    (out / f"{label}.refdiff.txt").write_text(proc.stdout + proc.stderr, encoding="utf-8")
    verdict = next((l for l in proc.stdout.splitlines() if l.startswith("RESULT")), "RESULT none: " + proc.stderr.strip()[:200])
    return proc.returncode, verdict


def main(argv):
    ap = argparse.ArgumentParser(prog="determinism-check.py")
    ap.add_argument("--out", required=False)
    ap.add_argument("--sets", default=",".join(SETS))
    ap.add_argument("--pairs", default="same,cross")
    ap.add_argument("--repeat", type=int, default=1)
    ap.add_argument("--seconds", type=int, default=600)
    ap.add_argument("--switch", action="append", default=[], help="an extra VAR=value for every run")
    ap.add_argument("--list", action="store_true")
    ap.add_argument("--dry-run", action="store_true")
    try:
        args = ap.parse_args(argv)
    except SystemExit:
        return 2
    if args.list:
        for name, (picks, stage) in SETS.items():
            print(f"{name}: PICKS={picks} STAGE={stage}")
        return 0
    sets = args.sets.split(",")
    pairs = args.pairs.split(",")
    if not args.out or any(s not in SETS for s in sets) or any(p not in ("same", "cross") for p in pairs):
        print("determinism-check.py: --out DIR, --sets from --list, --pairs same and/or cross", file=sys.stderr)
        return 2
    out = pathlib.Path(args.out)
    out.mkdir(parents=True, exist_ok=True)
    stamp = datetime.datetime.now().strftime("%m%d-%H%M")
    worst, rows = 0, []
    for rep in range(args.repeat):
        for s in sets:
            picks, stage = SETS[s]
            switches = [f"PICKS={picks}", f"STAGE={stage}"] + args.switch
            for kind in pairs:
                a_name, b_name = f"chk-{stamp}-{s}-{kind}{rep}-a", f"chk-{stamp}-{s}-{kind}{rep}-b"
                if args.dry_run:
                    print(f"would run {kind}: {a_name} (desktop) and {b_name} ({'desktop' if kind == 'same' else 'laptop'}) {switches}")
                    continue
                if kind == "same":
                    ra = run_desktop(a_name, args.seconds, switches, out)
                    rb = run_desktop(b_name, args.seconds, switches, out)
                else:
                    results = {}
                    lap = threading.Thread(target=lambda: results.update(b=run_laptop(b_name, args.seconds, switches, out)))
                    lap.start()
                    ra = run_desktop(a_name, args.seconds, switches, out)
                    lap.join()
                    rb = results["b"]
                finals = all(" final " in r[0] for r in (ra, rb))
                code, verdict = refdiff(ra[1], rb[1], out, f"{s}-{kind}{rep}")
                if not finals:
                    code = max(code, 3)
                    verdict += f" (runs: {ra[0]} | {rb[0]})"
                worst = max(worst, code, key=lambda c: {0: 0, 3: 1}.get(c, 2))  # a difference outranks a failed run
                rows.append(f"| {s} | {kind} | {a_name} / {b_name} | {verdict} |")
                print(rows[-1], flush=True)
    print("| Set | Pair | Runs | Verdict |\n|---|---|---|---|\n" + "\n".join(rows))
    print("DETERMINISM CHECK " + {0: "PASS", 1: "FAIL (a pair differs)", 3: "INCOMPLETE (a run failed)"}.get(worst, str(worst)))
    return worst


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
