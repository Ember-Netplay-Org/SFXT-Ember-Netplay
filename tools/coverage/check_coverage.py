"""Fails while the state coverage audit still lists MISSING state, or when what the code saves and hashes (the gap list,
FlowState, the hash masks, the ring keys, the globals other modules own) no longer matches what the audit was run
against. Python stdlib only.

usage: python -I tools/coverage/check_coverage.py [tools/coverage/state_coverage.json]

Exit 0: no MISSING range and the code agrees with the table. 1: MISSING ranges remain (listed). 2: the code differs from
the table's "declared" block, or a range the table counts as covered by an extra is no longer inside that extra
(re-run the audit: docs/design/EMBER_STATE_COVERAGE.md, "Re-running"). 3: the table cannot be read or lacks a block.
"""
import json
import os
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import declared  # noqa: E402

REPO = os.path.normpath(os.path.join(HERE, "..", ".."))
BLOCKS = ("declared", "ranges", "missing")


def _canon(x):
    return json.loads(json.dumps(x, sort_keys=True))


def disagreements(table, snap):
    """What the code (snap: declared.snapshot) says that the table does not: one line each."""
    out = []
    have = _canon(table["declared"])
    want = _canon(snap)
    for key in sorted(set(have) | set(want)):
        if key == "extras":
            a = {json.dumps(e, sort_keys=True) for e in have.get(key, [])}
            b = {json.dumps(e, sort_keys=True) for e in want.get(key, [])}
            out += ["extra in the table, not in the code: " + e for e in sorted(a - b)]
            out += ["extra in the code, not in the table: " + e for e in sorted(b - a)]
        elif have.get(key) != want.get(key):
            sub_a, sub_b = have.get(key) or {}, want.get(key) or {}
            changed = sorted(k for k in set(sub_a) | set(sub_b) if sub_a.get(k) != sub_b.get(k))
            out.append("%s differ from the table's for: %s" % (key, ", ".join(changed)))
    for r in table["ranges"]:
        part = r.get("extra", "")
        if r.get("coverage") != "covered" or not part or part.endswith(" live"):
            continue
        inside = any(e["part"] == part and declared.owns(e["owner"], r["owner"]) and e["kind"] == "saved" and
                     e["begin"] <= r["offset"] and r["offset"] + r["size"] <= e["end"] for e in snap["extras"])
        if not inside:
            out.append("%s +0x%X..+0x%X is covered by %s in the table, which the code no longer saves" %
                       (r["owner"], r["offset"], r["offset"] + r["size"], part))
    return out


def check(table, snap):
    """(exit code, lines)."""
    absent = [b for b in BLOCKS if b not in table]
    if absent:
        return 3, ["the table has no %s block" % ", ".join(absent)]
    bad = disagreements(table, snap)
    if bad:
        return 2, ["the code and the coverage table disagree (re-run the audit):"] + ["  " + b for b in bad]
    if table["missing"]:
        lines = ["%d MISSING ranges:" % len(table["missing"])]
        for m in table["missing"]:
            lines.append("  %s +0x%X..+0x%X  written by %s; read by %s%s" % (
                m["owner"], m["offset"], m["offset"] + m["size"], ", ".join(m.get("writers", [])[:2]),
                ", ".join(m.get("readers", [])[:2]), " (context mixing)" if m.get("cross_class") else ""))
        return 1, lines
    return 0, ["state coverage: no MISSING range; the code agrees with the table"]


def main(argv):
    path = argv[0] if argv else os.path.join(HERE, "state_coverage.json")
    try:
        with open(path, encoding="utf-8") as f:
            table = json.load(f)
    except (OSError, ValueError) as e:
        print("cannot read %s: %s" % (path, e))
        return 3
    code, lines = check(table, declared.snapshot(REPO))
    print("\n".join(lines))
    return code


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
