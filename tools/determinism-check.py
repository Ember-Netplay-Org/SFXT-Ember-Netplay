#!/usr/bin/env python3
"""The cross-process determinism check (docs/design/EMBER_DETERMINISM.md section 4): runs reference pairs of the same lab
battle and fails on any Peers-scope or simulation difference between the two runs of a pair (tools/refdiff.py).

Each run is one reference run (synctest depth 0, the frame record on, one match) started by a rig's run script, as
instance 1 or 2 of its machine (two copies per machine at once):
  desktop  laptop-setup\\windows\\sfxt-det-run.ps1 run <name> <seconds> INSTANCE=i PICKS=... STAGE=...
  laptop   ~/sf4/bin/sfxt-det-run.sh run <name> <seconds> INSTANCE=i PICKS=... STAGE=... over ssh (fetched with scp)
The two runs of a pair start at the same time:
  same    two desktop copies                     cross   a desktop copy and a laptop (Proton) copy
  laptop  two laptop copies (the later window has the focus, the other not: each run's focus.txt says which)
  menu    two desktop copies, the second walking another menu (PRE=...) before the Versus
  res, aspect, wide, vsync, quality   two desktop copies with different display or graphics settings (INI=...)
  fullscreen, mixed                   a windowed desktop copy and a fullscreen laptop copy, other settings too
Each run reports its battle's frame rate and the size of one grab of its window ("display:"), in the table's last column.
Pairs whose machine slots are free run at the same time; --repeat N plays each pair N times (N matches per set).

One match per run: a rematch is not a new lab battle (the game keeps its System, so the lab's record runs on through it),
and the run script's confirm presses on the result screen and the winner's outro land on different frames in two
processes (they are timed by the clock), so a record's frames after its first result do not line up with the other's.

Every run's log must show the forced match really applied: `match: forcing picks <PICKS>, stage <STAGE>` and, for
the battle, `match: request filled without the select screens` (a battle reached through the select screens plays the
menu's own picks). A run that fails it, or does not reach its result, makes its pair INCOMPLETE.

Usage: determinism-check.py --out DIR [--sets a,b] [--pairs same,cross,laptop,menu] [--repeat N] [--seconds S]
Exit: 0 every comparison equal; 1 one differs; 3 a run failed (not comparable); 2 bad usage.
"""
import argparse
import datetime
import os
import pathlib
import shlex
import subprocess
import sys
import threading
import time

HERE = pathlib.Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
import sfxtlog  # noqa: E402

SETS = {
    "projectiles": ("RYU,GUL,KEN,DSM", "ELV/0"),
    "items": ("CDY,VEG,PCM,CMG", "ELV/0"),
    "tekken": ("KAZ,HEI,MGM,RAV", "ELV/0"),
    "floors": ("RYU,GUL,KEN,DSM", "MSR/0"),
    # Stages with background life: Jurassic Era Research Facility (two floors, its animals) and the Half Pipe (two
    # floors, its crowd).
    "jurassic": ("RYU,GUL,KEN,DSM", "JUR/0"),
    "halfpipe": ("RYU,GUL,KEN,DSM", "HFP/0"),
    # All floors (a stage code without a floor: floor 0 and the floor-change gate, the original's default): a round won by
    # a KO that does not end the match moves the battle to the next floor (FloorChangeDemo).
    # The guests (Pac-Man, Mega Man, Toro, Kuro; Cole is in items) and the Tekken side (Kazuya, Nina, King, Ogre;
    # Heihachi is in tekken).
    "guests": ("PCM,MGM,WHC,BLC", "ELV/0"),
    "tekken2": ("KAZ,NIN,KIN,OGR", "ELV/0"),
    "msr": ("RYU,GUL,KEN,DSM", "MSR"),
    "jur": ("RYU,GUL,KEN,DSM", "JUR"),
    "hfp": ("RYU,GUL,KEN,DSM", "HFP"),
}
# The other menu history: down to the row the walk takes, into its submenu, back out, up again; the walk then goes down
# and confirms into Versus as always (a deeper detour, down twice into the third row, ends on the benchmark screen).
MENU_DETOUR = "2,40,80,1"
# The display axis: the two copies of a pair with different display and graphics settings, each in its run's own
# config.ini (the rig scripts' INI=Section/Key=Value,...). The rig's base is 1280x720 windowed, Aspect AUTO, VSync off,
# variable frame rate, BgDetail HIGH, shadows and motion blur on, no MSAA. Fullscreen only on the laptop (the desktop
# rule: windowed copies only).
LOW = "GRAPHICS/BgDetail=LOW,GRAPHICS/CharacterShadows=OFF,GRAPHICS/MotionBlur=OFF,GRAPHICS/MSAA=NONE"
HIGH = "GRAPHICS/BgDetail=HIGH,GRAPHICS/CharacterShadows=ON,GRAPHICS/MotionBlur=ON,GRAPHICS/MSAA=8x"
PAIRS = {  # kind: (machine of run a, machine of run b, extra switches of run a, of run b)
    "same": ("desktop", "desktop", [], []),
    "cross": ("desktop", "laptop", [], []),
    "laptop": ("laptop", "laptop", [], []),
    "menu": ("desktop", "desktop", [], [f"PRE={MENU_DETOUR}"]),
    "res": ("desktop", "desktop", ["INI=DISPLAY/Resolution=1280x720"], ["INI=DISPLAY/Resolution=1920x1080"]),
    "aspect": ("desktop", "desktop", ["INI=DISPLAY/Resolution=1280x720,DISPLAY/Aspect=16:9"],
               ["INI=DISPLAY/Resolution=1024x768,DISPLAY/Aspect=4:3"]),
    "wide": ("desktop", "desktop", ["INI=DISPLAY/Resolution=2560x1080,DISPLAY/Aspect=AUTO"],
             ["INI=DISPLAY/Resolution=1680x1050,DISPLAY/Aspect=16:10"]),
    "vsync": ("desktop", "desktop", ["INI=DISPLAY/VSync=ON,DISPLAY/FrameRate=FIXED"],
              ["INI=DISPLAY/VSync=OFF,DISPLAY/FrameRate=VARIABLE"]),
    "quality": ("desktop", "desktop", [f"INI={LOW}"], [f"INI={HIGH}"]),
    # One graphics setting at a time (what of `quality` reaches a hashed word).
    "bg": ("desktop", "desktop", ["INI=GRAPHICS/BgDetail=LOW"], ["INI=GRAPHICS/BgDetail=HIGH"]),
    "shadows": ("desktop", "desktop", ["INI=GRAPHICS/CharacterShadows=OFF"], ["INI=GRAPHICS/CharacterShadows=ON"]),
    "blur": ("desktop", "desktop", ["INI=GRAPHICS/MotionBlur=OFF"], ["INI=GRAPHICS/MotionBlur=ON"]),
    "msaa": ("desktop", "desktop", ["INI=GRAPHICS/MSAA=NONE"], ["INI=GRAPHICS/MSAA=8x"]),
    "fullscreen": ("desktop", "laptop", ["INI=DISPLAY/Resolution=1280x720"],
                   ["INI=DISPLAY/FullScreen=ON,DISPLAY/Resolution=1920x1080"]),
    # The camera's display terms: one size and aspect on both machines (the laptop's windowed size is tiled by its
    # compositor, so fullscreen there), and two 16:9 sizes on the desktop (its monitor lists 1920x1080 and 2560x1440).
    "camcross": ("desktop", "laptop", ["INI=DISPLAY/Resolution=1920x1080"],
                 ["INI=DISPLAY/FullScreen=ON,DISPLAY/Resolution=1920x1080"]),
    # 4:3 against 16:9: fullscreen 4:3 on the laptop (two fullscreen copies there at once lost one), a 16:9 window on the
    # desktop.
    "camaspect": ("laptop", "desktop", ["INI=DISPLAY/FullScreen=ON,DISPLAY/Resolution=1024x768,DISPLAY/Aspect=4:3"],
                  ["INI=DISPLAY/Resolution=1920x1080,DISPLAY/Aspect=16:9"]),
    "camres": ("desktop", "desktop", ["INI=DISPLAY/Resolution=1920x1080"], ["INI=DISPLAY/Resolution=2560x1440"]),
    "mixed": ("desktop", "laptop", [f"INI=DISPLAY/Resolution=1920x1080,DISPLAY/VSync=ON,{HIGH}"],
              [f"INI=DISPLAY/FullScreen=ON,DISPLAY/Resolution=1280x720,DISPLAY/Aspect=16:9,{LOW}"]),
}
DESKTOP_RUN = os.environ.get("DET_DESKTOP_RUN", r"powershell -NoProfile -ExecutionPolicy Bypass -File "
                             r"C:\Users\Kate\Desktop\sf4\laptop-setup\windows\sfxt-det-run.ps1")
DESKTOP_RUNS = os.environ.get("DET_DESKTOP_RUNS", r"D:\sfxt-test\det\runs")
LAPTOP_HOST = os.environ.get("DET_LAPTOP_HOST", "laptop")
LAPTOP_RUN = os.environ.get("DET_LAPTOP_RUN", "~/sf4/bin/sfxt-det-run.sh")
LAPTOP_RUNS = os.environ.get("DET_LAPTOP_RUNS", "sf4/scratch/sfxt/det/runs")
STAGGER_S = 20
# The log lines a run is judged by: its result, its coverage counts and the forced match it took.
LOG_KINDS = (sfxtlog.GameResult, sfxtlog.CoverageBattle, sfxtlog.MatchForced, sfxtlog.DeveloperLaunch,
             sfxtlog.RequestFilled)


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
    """One reference run; its result line, its folder of frame records and its log's records (LOG_KINDS)."""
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
    shown = next((line[len("display: "):] for line in text.splitlines() if line.startswith("display: ")), "-")
    log_records = [line.record for line in sfxtlog.read(log, *LOG_KINDS)] if log.exists() else []
    result = next((r for r in log_records if isinstance(r, sfxtlog.GameResult)), None)
    if result:
        shown += f", result at {result.frame}: side {result.winner_side}, rounds {result.rounds[0]}-{result.rounds[1]}"
    coverage = next((r for r in log_records if isinstance(r, sfxtlog.CoverageBattle) and r.battle == 1), None)
    if coverage:  # lab/Coverage: the scene requests that say how the rounds went
        flows = coverage.flows
        shown += ", " + " ".join(f"{k} {flows.get(k, 0)}" for k in ("FloorChangeDemo", "RoundDoubleKODemo", "MatchDrawDemo"))
    return done, folder, log_records, shown


def forced_problems(log_records, picks, stage):
    """Why a run's battles may not be the forced match (empty: they are)."""
    problems = []
    # The sidecar's forced match ("forcing picks ..., stage ...") or the product line's developer launch ("developer
    # launch ... on ..., 3 round(s) ..."), and the request it filled.
    forced = [(r.picks, r.stage) for r in log_records if isinstance(r, sfxtlog.MatchForced)]
    forced += [(r.picks, r.stage.split("/")[0] if r.all_floors else r.stage)
               for r in log_records if isinstance(r, sfxtlog.DeveloperLaunch)]
    if (picks, stage) not in forced:
        problems.append(f"the log forces {forced or 'nothing'}, not {picks} on {stage}")
    if not any(isinstance(r, sfxtlog.RequestFilled) for r in log_records):
        problems.append("no battle took the forced request (the select screens' picks were played)")
    if not any(isinstance(r, sfxtlog.GameResult) for r in log_records):
        problems.append("no result")
    return problems


def refdiff(a, b, out, label):
    proc = subprocess.run([sys.executable, "-I", str(HERE / "refdiff.py"), str(a), str(b)], capture_output=True, text=True)
    (out / f"{label}.refdiff.txt").write_text(proc.stdout + proc.stderr, encoding="utf-8")
    verdict = next((l for l in proc.stdout.splitlines() if l.startswith("RESULT")), "RESULT none: " + proc.stderr.strip()[:200])
    return proc.returncode, verdict


def pair(kind, set_name, rep, args, slots, out, stamp, rows, lock):
    picks, stage = SETS[set_name]
    machine_a, machine_b, extra_a, extra_b = PAIRS[kind]
    base = [f"PICKS={picks}", f"STAGE={stage}"] + args.switch
    names = (f"chk-{stamp}-{set_name}-{kind}{rep}-a", f"chk-{stamp}-{set_name}-{kind}{rep}-b")
    machines = [machine_a, machine_b]
    instances = slots.take(machines)
    try:
        results = [None, None]
        threads = [threading.Thread(target=lambda i=i, m=m, n=n, s=s: results.__setitem__(i, run(m, n, args.seconds, s, out)))
                   for i, (m, n, s) in enumerate(zip(machines, names, [base + extra_a + [f"INSTANCE={instances[0]}"],
                                                                         base + extra_b + [f"INSTANCE={instances[1]}"]]))]
        for i, t in enumerate(threads):
            # Two launchers of one rig must not copy the sidecar to its run copy at the same moment (the game whose
            # copy is being rewritten fails to load it: 0xC0000043): the second starts a little later.
            if i and machines[0] == machines[1]:
                time.sleep(STAGGER_S)
            t.start()
        for t in threads:
            t.join()
    finally:
        slots.give(machines, instances)
    (done_a, folder_a, log_a, shown_a), (done_b, folder_b, log_b, shown_b) = results
    problems = [f"{n}: {p}" for n, log in zip(names, (log_a, log_b)) for p in forced_problems(log, picks, stage)]
    code, verdict = refdiff(folder_a, folder_b, out, f"{set_name}-{kind}{rep}")
    if problems:
        code = 3 if code == 0 else code
        verdict += " (" + "; ".join(problems) + ")"
    with lock:
        rows.append(f"| {set_name} | {kind} | {names[0]} ({machine_a}) / {names[1]} ({machine_b}) | {verdict} | "
                    f"{shown_a} / {shown_b} |")
        print(rows[-1], flush=True)
    return [code]


def main(argv):
    ap = argparse.ArgumentParser(prog="determinism-check.py")
    ap.add_argument("--out", required=False)
    ap.add_argument("--sets", default=",".join(SETS))
    ap.add_argument("--pairs", default="same,cross")
    ap.add_argument("--repeat", type=int, default=1)
    ap.add_argument("--seconds", type=int, default=900)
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
        for kind, (a, b, extra_a, extra_b) in PAIRS.items():
            print(f"pair {kind}: {a} {' '.join(extra_a)} | {b} {' '.join(extra_b)}")
        return 0
    sets, kinds = args.sets.split(","), args.pairs.split(",")
    if not args.out or any(s not in SETS for s in sets) or any(k not in PAIRS for k in kinds):
        print("determinism-check.py: --out DIR, --sets and --pairs from --list", file=sys.stderr)
        return 2
    out = pathlib.Path(args.out)
    out.mkdir(parents=True, exist_ok=True)
    stamp = datetime.datetime.now().strftime("%m%d-%H%M")
    jobs = [(k, s, r) for r in range(args.repeat) for s in sets for k in kinds]
    if args.dry_run:
        for k, s, r in jobs:
            print(f"would run {k} {s} #{r}: {PAIRS[k][0]} and {PAIRS[k][1]}, PICKS={SETS[s][0]} STAGE={SETS[s][1]} "
                  f"a: {' '.join(PAIRS[k][2] + args.switch)} b: {' '.join(PAIRS[k][3] + args.switch)}")
        return 0
    slots, rows, lock, codes = Slots(), [], threading.Lock(), []
    threads = [threading.Thread(target=lambda j=j: codes.extend(pair(*j, args, slots, out, stamp, rows, lock))) for j in jobs]
    for t in threads:
        t.start()
    for t in threads:
        t.join()
    worst = max(codes, key=lambda c: {0: 0, 3: 1}.get(c, 2), default=3)  # a difference outranks a failed run
    print("| Set | Pair | Runs | Verdict | Display (fps, shot) |\n|---|---|---|---|---|\n" + "\n".join(rows))
    print("DETERMINISM CHECK " + {0: "PASS", 1: "FAIL (a pair differs)", 3: "INCOMPLETE (a run failed)"}.get(worst, str(worst)))
    return worst


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
