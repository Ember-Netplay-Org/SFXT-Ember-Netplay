#!/usr/bin/env python3
"""The cross-process determinism check (docs/design/EMBER_DETERMINISM.md section 4): runs reference pairs of the same lab
battle and fails on any Peers-scope or simulation difference between the two runs of a pair (tools/refdiff.py).

Each run is one reference run (synctest depth 0, the frame record on, MATCHES=n battles in one process) started by a
rig's run script, as instance 1 or 2 of its machine (two copies per machine at once):
  desktop  laptop-setup\\windows\\sfxt-det-run.ps1 run <name> <seconds> INSTANCE=i PICKS=... STAGE=...
  laptop   ~/sf4/bin/sfxt-det-run.sh run <name> <seconds> INSTANCE=i PICKS=... STAGE=... over ssh (fetched with scp)
The two runs of a pair start at the same time:
  same    two desktop copies                     cross   a desktop copy and a laptop (Proton) copy
  laptop  two laptop copies (the later window has the focus, the other not: each run's focus.txt says which)
  menu    two desktop copies, the second walking another menu (PRE=...) before the Versus
Pairs whose machine slots are free run at the same time. Besides battle against battle, every pair compares the first
run's second battle with the second run's first (a battle after a whole other battle in the process: `rematch`).

Every run's log must show the forced match really applied: `match: forcing picks <PICKS>, stage <STAGE>` and, for
the first battle, `match: request filled without the select screens` (a battle reached through the select screens plays
the menu's own picks; a rematch keeps the first battle's). A run that fails it, or does not reach all its results, makes
its pair INCOMPLETE.

Usage: determinism-check.py --out DIR [--sets a,b] [--pairs same,cross,laptop,menu] [--matches N] [--seconds S]
Exit: 0 every comparison equal; 1 one differs; 3 a run failed (not comparable); 2 bad usage.
"""
import argparse
import datetime
import os
import pathlib
import re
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
# The other menu history: down to the row the walk takes, into its submenu, back out, up again; the walk then goes down
# and confirms into Versus as always (a deeper detour, down twice into the third row, ends on the benchmark screen).
MENU_DETOUR = "2,40,80,1"
PAIRS = {  # kind: (machine of run a, machine of run b, extra switches of run b)
    "same": ("desktop", "desktop", []),
    "cross": ("desktop", "laptop", []),
    "laptop": ("laptop", "laptop", []),
    "menu": ("desktop", "desktop", [f"PRE={MENU_DETOUR}"]),
}
DESKTOP_RUN = os.environ.get("DET_DESKTOP_RUN", r"powershell -NoProfile -ExecutionPolicy Bypass -File "
                             r"C:\Users\Kate\Desktop\sf4\laptop-setup\windows\sfxt-det-run.ps1")
DESKTOP_RUNS = os.environ.get("DET_DESKTOP_RUNS", r"D:\sfxt-test\det\runs")
LAPTOP_HOST = os.environ.get("DET_LAPTOP_HOST", "laptop")
LAPTOP_RUN = os.environ.get("DET_LAPTOP_RUN", "~/sf4/bin/sfxt-det-run.sh")
LAPTOP_RUNS = os.environ.get("DET_LAPTOP_RUNS", "sf4/scratch/sfxt/det/runs")


class Slots:
    """Two copies per machine: instance 1 and 2, taken and given back by the pairs' threads."""

    def __init__(self):
        self.free = {"desktop": [1, 2], "laptop": [1, 2]}
        self.cond = threading.Condition()

    def take(self, machines):
        with self.cond:
            while any(len(self.free[m]) < machines.count(m) for m in set(machines)):
                self.cond.wait()
            return [self.free[m].pop(0) for m in machines]

    def give(self, machines, instances):
        with self.cond:
            for m, i in zip(machines, instances):
                self.free[m].append(i)
                self.free[m].sort()
            self.cond.notify_all()


def run(machine, name, seconds, switches, out):
    """One reference run; its result line, its folder of frame records and its log text."""
    if machine == "desktop":
        cmd = shlex.split(DESKTOP_RUN, posix=False) + ["run", name, str(seconds)] + switches
        text = subprocess.run(cmd, capture_output=True, text=True, errors="replace").stdout
        folder, log = pathlib.Path(DESKTOP_RUNS) / name, pathlib.Path(DESKTOP_RUNS) / f"{name}.log"
    else:
        remote = " ".join([LAPTOP_RUN, "run", name, str(seconds)] + [shlex.quote(s) for s in switches])
        text = subprocess.run(["ssh", LAPTOP_HOST, remote], capture_output=True, text=True, errors="replace").stdout
        subprocess.run(["scp", "-q", "-r", f"{LAPTOP_HOST}:{LAPTOP_RUNS}/{name}", f"{LAPTOP_HOST}:{LAPTOP_RUNS}/{name}.log", str(out)])
        folder, log = out / name, out / f"{name}.log"
    (out / f"{name}.run.txt").write_text(text, encoding="utf-8")
    done = next((line for line in text.splitlines() if line.startswith("DET RUN DONE")), f"DET RUN DONE {name} (no result line)")
    log_text = log.read_text(encoding="utf-8", errors="replace").replace("\r", "") if log.exists() else ""
    return done, folder, log_text


def forced_problems(log_text, picks, stage, matches):
    """Why a run's battles may not be the forced match (empty: they are)."""
    problems = []
    forced = re.findall(r"^match: forcing picks (\S+), stage (\S+?)(?:, all human)?$", log_text, re.M)
    if (picks, stage) not in forced:
        problems.append(f"the log forces {forced or 'nothing'}, not {picks} on {stage}")
    if not re.search(r"^match: request filled without the select screens", log_text, re.M):
        problems.append("no battle took the forced request (the select screens' picks were played)")
    finals = len(re.findall(r"^game: result final", log_text, re.M))
    if finals < matches:
        problems.append(f"{finals} of {matches} results")
    return problems


def refdiff(a, b, out, label):
    proc = subprocess.run([sys.executable, "-I", str(HERE / "refdiff.py"), str(a), str(b)], capture_output=True, text=True)
    (out / f"{label}.refdiff.txt").write_text(proc.stdout + proc.stderr, encoding="utf-8")
    verdict = next((l for l in proc.stdout.splitlines() if l.startswith("RESULT")), "RESULT none: " + proc.stderr.strip()[:200])
    return proc.returncode, verdict


def pair(kind, set_name, rep, args, slots, out, stamp, rows, lock):
    picks, stage = SETS[set_name]
    machine_a, machine_b, extra_b = PAIRS[kind]
    base = [f"PICKS={picks}", f"STAGE={stage}", f"MATCHES={args.matches}"] + args.switch
    names = (f"chk-{stamp}-{set_name}-{kind}{rep}-a", f"chk-{stamp}-{set_name}-{kind}{rep}-b")
    machines = [machine_a, machine_b]
    instances = slots.take(machines)
    try:
        results = [None, None]
        threads = [threading.Thread(target=lambda i=i, m=m, n=n, s=s: results.__setitem__(i, run(m, n, args.seconds, s, out)))
                   for i, (m, n, s) in enumerate(zip(machines, names, [base + [f"INSTANCE={instances[0]}"],
                                                                         base + extra_b + [f"INSTANCE={instances[1]}"]]))]
        for t in threads:
            t.start()
        for t in threads:
            t.join()
    finally:
        slots.give(machines, instances)
    (done_a, folder_a, log_a), (done_b, folder_b, log_b) = results
    problems = [f"{n}: {p}" for n, log in zip(names, (log_a, log_b)) for p in forced_problems(log, picks, stage, args.matches)]
    comparisons = [("battles", folder_a, folder_b)]
    if args.matches >= 2:
        comparisons.append(("rematch", folder_a / "frames-2.txt", folder_b / "frames-1.txt"))
    codes = []
    for what, a, b in comparisons:
        code, verdict = refdiff(a, b, out, f"{set_name}-{kind}{rep}-{what}")
        if problems:
            code = max(code, 3) if code == 0 else code
            verdict += " (" + "; ".join(problems) + ")"
        codes.append(code)
        with lock:
            rows.append(f"| {set_name} | {kind} | {what} | {names[0]} ({machine_a}) / {names[1]} ({machine_b}) | {verdict} |")
            print(rows[-1], flush=True)
    return codes


def main(argv):
    ap = argparse.ArgumentParser(prog="determinism-check.py")
    ap.add_argument("--out", required=False)
    ap.add_argument("--sets", default=",".join(SETS))
    ap.add_argument("--pairs", default="same,cross")
    ap.add_argument("--repeat", type=int, default=1)
    ap.add_argument("--matches", type=int, default=5)
    ap.add_argument("--seconds", type=int, default=1800)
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
        for kind, (a, b, extra) in PAIRS.items():
            print(f"pair {kind}: {a} and {b} {' '.join(extra)}")
        return 0
    sets, kinds = args.sets.split(","), args.pairs.split(",")
    if not args.out or any(s not in SETS for s in sets) or any(k not in PAIRS for k in kinds) or args.matches < 1:
        print("determinism-check.py: --out DIR, --sets and --pairs from --list, --matches >= 1", file=sys.stderr)
        return 2
    out = pathlib.Path(args.out)
    out.mkdir(parents=True, exist_ok=True)
    stamp = datetime.datetime.now().strftime("%m%d-%H%M")
    jobs = [(k, s, r) for r in range(args.repeat) for s in sets for k in kinds]
    if args.dry_run:
        for k, s, r in jobs:
            print(f"would run {k} {s} #{r}: {PAIRS[k][0]} and {PAIRS[k][1]}, PICKS={SETS[s][0]} STAGE={SETS[s][1]} "
                  f"MATCHES={args.matches} {' '.join(PAIRS[k][2] + args.switch)}")
        return 0
    slots, rows, lock, codes = Slots(), [], threading.Lock(), []
    threads = [threading.Thread(target=lambda j=j: codes.extend(pair(*j, args, slots, out, stamp, rows, lock))) for j in jobs]
    for t in threads:
        t.start()
    for t in threads:
        t.join()
    worst = max(codes, key=lambda c: {0: 0, 3: 1}.get(c, 2), default=3)  # a difference outranks a failed run
    print("| Set | Pair | Compared | Runs | Verdict |\n|---|---|---|---|---|\n" + "\n".join(rows))
    print("DETERMINISM CHECK " + {0: "PASS", 1: "FAIL (a pair differs)", 3: "INCOMPLETE (a run failed)"}.get(worst, str(worst)))
    return worst


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
