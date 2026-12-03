#!/usr/bin/env python3
"""Compares the confirmed-frame checksums of two game logs (rollback rungs R3 and R4).

Reads `checkpoint: <frame> <hash>` lines (the CheckpointLog format in section 7 of
docs/design/EMBER_ROLLBACK_CORE.md) and `net: final frame <N> checksum <hex>` lines (what the current build
writes, and what sfxt-pair.sh sums compares). A battle marker, a line that starts `battle System` or
`e2e: battle <key> start` (optionally after a [timestamp]), starts a new battle: the n-th battle of one log is
compared with the n-th battle of the other. Lines before the first marker are battle 0. Within a battle a frame
is compared when both logs have it; the first line for a frame wins. Hashes compare as numbers, so 0x and leading
zeros do not matter.

Usage: checkpoints.py LOG_A LOG_B
Exit: 0 when at least one checkpoint was compared and every compared pair is equal; 1 otherwise; 2 on bad usage.
"""
import dataclasses
import re
import sys

BATTLE_START = re.compile(r"^(?:\[[^\]]*\]\s*)?(?:battle System\b|e2e: battle \S+ start\b)")
CHECKPOINT = re.compile(r"\bcheckpoint:\s+(\d+)\s+(?:0x)?([0-9a-fA-F]+)(?=\s|$)")
FINAL = re.compile(r"\bnet: final frame\s+(\d+)\s+checksum\s+(?:0x)?([0-9a-fA-F]+)(?=\s|$)")


@dataclasses.dataclass(frozen=True)
class Check:
    line: int
    text: str
    value: int


@dataclasses.dataclass
class Battle:
    number: int
    compared: int = 0
    only_a: int = 0
    only_b: int = 0
    mismatches: list = dataclasses.field(default_factory=list)  # (frame, Check from A, Check from B)

    @property
    def equal(self):
        return self.compared - len(self.mismatches)


def parse(path):
    """Returns {battle number: {frame: Check}} for one log file."""
    battles, battle = {}, 0
    with open(path, encoding="utf-8", errors="replace") as f:
        for number, raw in enumerate(f, 1):
            line = raw.rstrip("\r\n")
            if BATTLE_START.match(line):
                battle += 1
                continue
            m = CHECKPOINT.search(line) or FINAL.search(line)
            if m:
                frames = battles.setdefault(battle, {})
                frames.setdefault(int(m.group(1)), Check(number, line, int(m.group(2), 16)))
    return battles


def compare(a, b):
    rows = []
    for number in sorted(a.keys() | b.keys()):
        fa, fb = a.get(number, {}), b.get(number, {})
        both = sorted(fa.keys() & fb.keys())
        row = Battle(number, compared=len(both), only_a=len(fa.keys() - fb.keys()), only_b=len(fb.keys() - fa.keys()))
        row.mismatches = [(f, fa[f], fb[f]) for f in both if fa[f].value != fb[f].value]
        rows.append(row)
    return rows


def report(rows):
    for r in rows:
        print(f"battle {r.number}: compared {r.compared}, equal {r.equal}, only in A {r.only_a}, only in B {r.only_b}")
    compared = sum(r.compared for r in rows)
    mismatched = sum(len(r.mismatches) for r in rows)
    print(f"total: compared {compared}, equal {compared - mismatched}, "
          f"only in A {sum(r.only_a for r in rows)}, only in B {sum(r.only_b for r in rows)}")
    bad = next((r for r in rows if r.mismatches), None)
    if bad is not None:
        frame, ca, cb = bad.mismatches[0]
        print(f"first mismatch: battle {bad.number}, frame {frame}")
        print(f"  A line {ca.line}: {ca.text}")
        print(f"  B line {cb.line}: {cb.text}")
    if compared == 0:
        print("FAIL: no checkpoint lines in both logs")
        return 1
    if mismatched:
        print(f"FAIL: {mismatched} compared checkpoint(s) differ")
        return 1
    print("PASS")
    return 0


def main(argv):
    if len(argv) != 2:
        print("usage: checkpoints.py LOG_A LOG_B", file=sys.stderr)
        return 2
    try:
        a, b = parse(argv[0]), parse(argv[1])
    except OSError as e:
        print(f"checkpoints.py: {e}", file=sys.stderr)
        return 2
    return report(compare(a, b))


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
