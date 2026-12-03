"""Fails while the state coverage audit still lists MISSING state, or when the code's gap list (BattleExtras, FlowState)
or hash masks (HashMasks.cxx) no longer say what the audit was run against. Python stdlib only.

usage: python -I tools/coverage/check_coverage.py [tools/coverage/state_coverage.json]

Exit 0: no MISSING range and the code agrees with the table. 1: MISSING ranges remain (listed). 2: the code's extras or
masks differ from the table's "declared" block, or a range the table counts as covered by an extra is no longer inside
that extra (re-run the audit: docs/design/EMBER_STATE_COVERAGE.md, "Re-running"). 3: the table cannot be read.
"""
import json
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))

HERE = os.path.dirname(os.path.abspath(__file__))
REPO = os.path.normpath(os.path.join(HERE, "..", ".."))


def _norm_masks(masks):
    return {k: [{"scope": g["scope"], "ranges": [list(r) for r in (g["ranges"] or [])]} for g in v]
            for k, v in masks.items()}


def disagreements(table, extras, masks):
    """What the code (extras, masks) says that the table does not: a list of one-line reasons."""
    out = []
    declared = table.get("declared", {})
    want = sorted(json.dumps(e, sort_keys=True) for e in declared.get("extras", []))
    have = sorted(json.dumps(e, sort_keys=True) for e in extras)
    for e in sorted(set(want) - set(have)):
        out.append("extra in the table, not in the code: " + e)
    for e in sorted(set(have) - set(want)):
        out.append("extra in the code, not in the table: " + e)
    if _norm_masks(declared.get("masks", {})) != _norm_masks(masks):
        changed = sorted(set(declared.get("masks", {})) ^ set(masks)) or sorted(
            k for k in masks if _norm_masks({k: masks[k]}) != _norm_masks({k: declared.get("masks", {}).get(k, [])}))
        out.append("hash masks differ from the table's for: " + ", ".join(changed))
    for r in table.get("ranges", []):
        part = r.get("extra", "")
        if r.get("coverage") != "covered" or not part or "live" in part:
            continue
        inside = any(e["part"] == part and e["owner"] == r["owner"] and e["kind"] == "saved" and
                     e["begin"] <= r["offset"] and r["offset"] + r["size"] <= e["end"] for e in extras)
        if not inside:
            out.append("%s +0x%X..+0x%X is covered by %s in the table, which the code no longer saves" %
                       (r["owner"], r["offset"], r["offset"] + r["size"], part))
    return out


def check(table, extras, masks):
    """(exit code, lines)."""
    lines = []
    bad = disagreements(table, extras, masks)
    if bad:
        return 2, ["the code and the coverage table disagree (re-run the audit):"] + ["  " + b for b in bad]
    missing = table.get("missing", [])
    if missing:
        lines.append("%d MISSING ranges:" % len(missing))
        for m in missing:
            lines.append("  %s +0x%X..+0x%X  written by %s; read by %s" % (
                m["owner"], m["offset"], m["offset"] + m["size"], ", ".join(m.get("writers", [])[:2]),
                ", ".join(m.get("readers", [])[:2])))
        return 1, lines
    return 0, ["state coverage: no MISSING range; extras and masks agree with the table"]


def main(argv):
    path = argv[0] if argv else os.path.join(HERE, "state_coverage.json")
    try:
        with open(path, encoding="utf-8") as f:
            table = json.load(f)
    except (OSError, ValueError) as e:
        print("cannot read %s: %s" % (path, e))
        return 3
    import declared
    code, lines = check(table, declared.extras(REPO), declared.masks(REPO))
    print("\n".join(lines))
    return code


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
