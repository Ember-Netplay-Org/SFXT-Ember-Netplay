#!/usr/bin/env python3
"""Two copies around the moments a battle's coverage line names: what the rollbacks did there and whether the two
pictures of the confirmed frames there agree.

usage: python -I tools/event-pair.py <pair.tsv> <a.log> <b.log> [--window 45] [--keys REGEX] [--battle N]

<pair.tsv> is frame-pair.py's output (run with --logs, so frames a copy showed predicted are already left out); the logs
are the copies' sfxt.log with the coverage frame lines ("coverage: frame F: <key>", lab/NetplayCoverage) and the present
probe's rollback lines (SFXT_PRESENT_PROBE=1). For each event of copy A in battle N (default 1) whose key matches
--keys: whether copy B logged the same key within 2 frames, the rollbacks on either copy whose replay touched
[F - window, F + window] (count, deepest), and the confirmed frames of that window compared: how many, how many differ by
more than 3 grey levels, the largest mean difference and where. Standard library only.
"""
import argparse
import re
import sys

EVENT = re.compile(r"^coverage: frame (-?\d+): (.+)$")
ROLLBACK = re.compile(r"^rollback: present \d+: shown (-?\d+) -> loaded (-?\d+), replayed \d+ to (-?\d+)")
BATTLE_END = re.compile(r"^coverage: battle \d+: ")
DEFAULT_KEYS = r"FloorChange|RoundResult|DoubleKO|Draw|MatchResult|Finish|TimeOver|Assault|Pandora|Change|Super|Cross|Gem"


def read(path, battle):
    events, rollbacks, n = [], [], 1
    with open(path, encoding="utf-8", errors="replace") as f:
        for line in f:
            line = line.rstrip("\r\n")
            if BATTLE_END.match(line) and "match tallies" not in line:
                n += 1
                continue
            if n != battle:
                continue
            m = EVENT.match(line)
            if m:
                events.append((int(m.group(1)), m.group(2)))
                continue
            m = ROLLBACK.match(line)
            if m:
                rollbacks.append((int(m.group(2)), int(m.group(3))))
    return events, rollbacks


def read_pair(path):
    rows = {}
    with open(path) as f:
        next(f)
        for line in f:
            frame, mean, left, right, p99 = line.split("\t")
            rows[int(frame)] = float(mean)
    return rows


def main(argv):
    ap = argparse.ArgumentParser()
    ap.add_argument("pair")
    ap.add_argument("a")
    ap.add_argument("b")
    ap.add_argument("--window", type=int, default=45)
    ap.add_argument("--keys", default=DEFAULT_KEYS)
    ap.add_argument("--battle", type=int, default=1)
    x = ap.parse_args(argv[1:])
    keys = re.compile(x.keys)
    pair = read_pair(x.pair)
    ea, ra = read(x.a, x.battle)
    eb, rb = read(x.b, x.battle)
    print(f"battle {x.battle}: A {len(ea)} events, {len(ra)} rollbacks; B {len(eb)} events, {len(rb)} rollbacks; {len(pair)} confirmed frames paired")
    print("frame\tkey\ton B\trollbacks A/B (deepest)\tframes compared\tover 3\tlargest (at)")
    for frame, key in ea:
        if not keys.search(key):
            continue
        on_b = any(k == key and abs(f - frame) <= 2 for f, k in eb)
        lo, hi = frame - x.window, frame + x.window
        near_a = [to - loaded for loaded, to in ra if loaded <= hi and to >= lo]
        near_b = [to - loaded for loaded, to in rb if loaded <= hi and to >= lo]
        window = [(pair[f], f) for f in range(lo, hi + 1) if f in pair]
        over = sum(1 for d, _ in window if d > 3)
        largest = max(window) if window else (0.0, -1)
        print(f"{frame}\t{key}\t{'yes' if on_b else 'NO'}\t{len(near_a)}/{len(near_b)} ({max(near_a + near_b, default=0)})\t"
              f"{len(window)}\t{over}\t{largest[0]:.2f} ({largest[1]})")
    missing = [(f, k) for f, k in eb if keys.search(k) and not any(kk == k and abs(ff - f) <= 2 for ff, kk in ea)]
    for f, k in missing:
        print(f"{f}\t{k}\tonly on B")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
