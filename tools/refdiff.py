#!/usr/bin/env python3
"""Aligns two reference runs' frame records by battle frame and names the first difference (docs/design/EMBER_DETERMINISM.md).

A frame record is what the in-game lab writes under SFXT_LAB_FRAMES (src/lab/FrameRecord.hxx): per state frame an
`f` line (inputs fed, inputs ignored, sim RNG stream, spawn clock, Local and Peers hash), a `p` line per scope (every
part's entries/stale/sum) and with SFXT_LAB_FRAMES=2 an `e` line per scope (every entry's hash). Two healthy processes
playing the same lab battle must agree on every Peers hash and on the stream, the clock and the ignored flag of every
frame; Local hashes also cover per-machine words (heap pointers), so they are reported, not judged, unless --local.

Usage:
  refdiff.py A B [--local] [--dumps-a DIR --dumps-b DIR] [--parts N]
A and B are frame-record files (frames-<battle>.txt), compared whatever their battle numbers (a process's second battle
against another's first), or folders holding them, compared battle by battle.
With dump folders (SFXT_LAB_FRAME_DUMPS: ref-<battle>-<frame>-<scope>.txt) the first frame whose dumps differ is shown
down to byte ranges, per part and entry.

Exit: 0 every compared frame agrees (Peers, stream, clock, ignored; Local too with --local); 1 something differs;
3 the runs are not the same battle (their inputs differ) or nothing was compared; 2 bad usage.
"""
import argparse
import dataclasses
import os
import pathlib
import re
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import sfxtlog  # noqa: E402

RECORD = re.compile(r"^frames-(\d+)\.txt$")
SIM_FIELDS = ("ignored", "stream", "clock")


@dataclasses.dataclass
class Frame:
    frame: int
    ignored: int
    pads: str
    stream: int
    clock: int
    hashes: dict                                          # scope ('L' / 'P') -> int
    parts: dict = dataclasses.field(default_factory=dict)    # scope -> {part: (entries, stale, sum)}
    entries: dict = dataclasses.field(default_factory=dict)  # scope -> [(part, ordinal, hash)]


class RecordError(Exception):
    pass


def parse_record(path):
    """Returns {frame: Frame} for one frame-record file. The first line for a frame wins."""
    frames = {}
    with open(path, encoding="utf-8", errors="replace") as f:
        for number, raw in enumerate(f, 1):
            if not raw.endswith("\n"):
                break  # the last line of a record cut by the process's end
            line = raw.rstrip("\r\n")
            if not line or line.startswith("#"):
                continue
            fields = line.split(" ")
            try:
                kind, frame = fields[0], int(fields[1])
                if kind == "f":
                    if frame not in frames:
                        frames[frame] = Frame(frame, int(fields[2]), fields[3], int(fields[4], 16), int(fields[5]),
                                              {"L": int(fields[6], 16), "P": int(fields[7], 16)})
                elif kind == "p":
                    target = frames[frame].parts
                    if fields[2] not in target:
                        parts = {}
                        for token in fields[3:]:
                            name, value = token.rsplit("=", 1)
                            entries, stale, total = value.split("/")
                            parts[name] = (int(entries), int(stale), int(total, 16))
                        target[fields[2]] = parts
                elif kind == "e":
                    target = frames[frame].entries
                    if fields[2] not in target:
                        target[fields[2]] = [parse_entry(token) for token in fields[3:]]
                else:
                    raise ValueError(f"unknown line kind {kind!r}")
            except (IndexError, KeyError, ValueError) as e:
                raise RecordError(f"{path} line {number}: {e}: {line[:120]}") from None
    return frames


def parse_entry(token):
    """(part, ordinal, hash) of `part#ordinal[@owner+offset]=hash`."""
    name, value = token.rsplit("=", 1)
    part, ordinal = name.rsplit("#", 1)
    return part, int(ordinal.split("@", 1)[0]), int(value, 16)


def records(path):
    """{battle: path} for a record file or a folder of them."""
    p = pathlib.Path(path)
    if p.is_dir():
        found = {int(m.group(1)): q for q in p.iterdir() if (m := RECORD.match(q.name))}
        if not found:
            raise RecordError(f"{p}: no frames-<battle>.txt")
        return found
    m = RECORD.match(p.name)
    return {int(m.group(1)) if m else 1: p}


@dataclasses.dataclass
class Difference:
    first: int = None
    count: int = 0

    def note(self, frame):
        if self.first is None:
            self.first = frame
        self.count += 1


@dataclasses.dataclass
class BattleDiff:
    battle: int
    frames_a: int
    frames_b: int
    compared: int = 0
    inputs: Difference = dataclasses.field(default_factory=Difference)
    sim: dict = dataclasses.field(default_factory=lambda: {k: Difference() for k in SIM_FIELDS})
    scopes: dict = dataclasses.field(default_factory=lambda: {"P": Difference(), "L": Difference()})
    parts: dict = dataclasses.field(default_factory=lambda: {"P": {}, "L": {}})   # scope -> {part: Difference}
    first_parts: dict = dataclasses.field(default_factory=dict)   # scope -> [(part, a value, b value)] at its first difference
    first_entries: dict = dataclasses.field(default_factory=dict)  # scope -> [lines]

    def failed(self, local):
        return (any(d.first is not None for d in self.sim.values()) or self.scopes["P"].first is not None
                or (local and self.scopes["L"].first is not None))


def differing_parts(a, b):
    names = list(a) + [n for n in b if n not in a]
    return [(n, a.get(n), b.get(n)) for n in names if a.get(n) != b.get(n)]


def differing_entries(a, b, part):
    """What differs among one part's entries: by ordinal, and whether the sets of hashes differ at all."""
    ea = [(o, h) for p, o, h in a if p == part]
    eb = [(o, h) for p, o, h in b if p == part]
    by_ordinal = [o for (o, h), (_, g) in zip(ea, eb) if h != g]
    same_set = sorted(h for _, h in ea) == sorted(h for _, h in eb)
    text = f"{part}: entries {len(ea)}/{len(eb)}"
    if same_set and len(ea) == len(eb):
        return text + ", the same hashes in another order (order of the objects met, not their state)"
    only_a = sorted(set(h for _, h in ea) - set(h for _, h in eb))
    only_b = sorted(set(h for _, h in eb) - set(h for _, h in ea))
    return (text + f", differing ordinals {by_ordinal[:12]}{' ...' if len(by_ordinal) > 12 else ''}, "
            f"{len(only_a)} hashes only in A, {len(only_b)} only in B")


def compare(battle, a, b):
    d = BattleDiff(battle, len(a), len(b))
    for frame in sorted(a.keys() & b.keys()):
        fa, fb = a[frame], b[frame]
        d.compared += 1
        if fa.pads != fb.pads:
            d.inputs.note(frame)
        for k in SIM_FIELDS:
            if getattr(fa, k) != getattr(fb, k):
                d.sim[k].note(frame)
        for scope in ("P", "L"):
            if fa.hashes[scope] == fb.hashes[scope]:
                continue
            d.scopes[scope].note(frame)
            parts = differing_parts(fa.parts.get(scope, {}), fb.parts.get(scope, {}))
            for name, _, _ in parts:
                d.parts[scope].setdefault(name, Difference()).note(frame)
            if scope not in d.first_parts:
                d.first_parts[scope] = parts
                if scope in fa.entries and scope in fb.entries:
                    d.first_entries[scope] = [differing_entries(fa.entries[scope], fb.entries[scope], n) for n, _, _ in parts]
    return d


def fmt_part(value):
    return "absent" if value is None else f"{value[0]}/{value[1]}/{value[2]:016x}"


def report(d, out, parts_shown):
    print(f"battle {d.battle}: {d.compared} frames compared (A {d.frames_a}, B {d.frames_b})", file=out)
    rows = [("inputs", d.inputs)] + [(k, d.sim[k]) for k in SIM_FIELDS] + [("peers", d.scopes["P"]), ("local", d.scopes["L"])]
    for label, diff in rows:
        text = "equal" if diff.first is None else f"first difference at frame {diff.first} ({diff.count} frames differ)"
        print(f"  {label + ':':8} {text}", file=out)
    for scope, label in (("P", "peers"), ("L", "local")):
        if scope not in d.first_parts:
            continue
        first = d.scopes[scope].first
        print(f"  {label} at frame {first}:", file=out)
        for name, va, vb in d.first_parts[scope][:parts_shown]:
            print(f"    {name}: A {fmt_part(va)}  B {fmt_part(vb)}", file=out)
        if not d.first_parts[scope]:
            print("    (no part differs: the scope's hash folds the parts in another way, or the records lack p lines)", file=out)
        for line in d.first_entries.get(scope, [])[:parts_shown]:
            print(f"    entries: {line}", file=out)
        ranked = sorted(d.parts[scope].items(), key=lambda kv: (kv[1].first, -kv[1].count))
        print(f"  {label} parts that ever differ ({len(ranked)}), by first frame:", file=out)
        for name, diff in ranked[:parts_shown]:
            print(f"    {name}: first {diff.first}, {diff.count} frames", file=out)


# ---- state dumps (src/battle/DumpLines.hxx lines) ----

def dump_parts(lines):
    """{(part, ordinal): {offset: byte}} of state dump lines (sfxtlog.DumpLine)."""
    parts = {}
    for line in lines:
        target = parts.setdefault((line.part, line.ordinal), {})
        for i, value in enumerate(line.data):
            target[line.offset + i] = value
    return parts


def parse_dump(path):
    """{(part, ordinal): {offset: byte}} of one state dump."""
    return dump_parts(sfxtlog.read_dump(path))


def byte_runs(a, b, gap=4, at_most=6):
    """The first differing runs of two parts' bytes: [(begin, end, a bytes, b bytes)]."""
    offsets = sorted(set(a) | set(b))
    runs, run = [], None
    for o in offsets:
        if a.get(o) == b.get(o):
            continue
        if run and o - run[1] <= gap:
            run[1] = o + 1
        else:
            if run:
                runs.append(run)
            run = [o, o + 1]
        if len(runs) >= at_most:
            break
    if run and len(runs) < at_most:
        runs.append(run)
    show = lambda m, r: "".join("--" if m.get(o) is None else f"{m[o]:02x}" for o in range(r[0], min(r[1], r[0] + 12)))
    return [(r[0], r[1], show(a, r), show(b, r)) for r in runs]


def dump_diff(pa, pb, shown):
    """Two dumps' entries ({(part, ordinal): {offset: byte}}): how many there are, and one line per differing entry (at
    most `shown`, then a count): its byte runs with both sides' bytes, or which side alone has it."""
    keys = list(pa) + [k for k in pb if k not in pa]
    differing = [k for k in keys if pa.get(k) != pb.get(k)]
    lines = []
    for key in differing[:shown]:
        if key not in pa or key not in pb:
            lines.append(f"{key[0]} #{key[1]}: only in {'B' if key not in pa else 'A'}")
            continue
        runs = " ".join(f"+0x{s:X}..+0x{e:X}: {x}/{y}" for s, e, x, y in byte_runs(pa[key], pb[key]))
        lines.append(f"{key[0]} #{key[1]}: {runs}")
    if len(differing) > shown:
        lines.append(f"... {len(differing) - shown} more")
    return len(keys), len(differing), lines


def dump_report(battle, dir_a, dir_b, out, parts_shown):
    """The first dumped frame whose scope dumps differ, per scope, down to byte runs. True when any dump differs."""
    pattern = re.compile(rf"^ref-{battle}-(\d+)-(local|peers)\.txt$")
    found = {}
    for which, folder in (("a", dir_a), ("b", dir_b)):
        for q in pathlib.Path(folder).iterdir():
            m = pattern.match(q.name)
            if m:
                found.setdefault((int(m.group(1)), m.group(2)), {})[which] = q
    any_diff = False
    for scope in ("peers", "local"):
        frames = sorted(f for (f, s), v in found.items() if s == scope and len(v) == 2)
        if not frames:
            continue
        for frame in frames:
            _, differing, lines = dump_diff(parse_dump(found[(frame, scope)]["a"]), parse_dump(found[(frame, scope)]["b"]),
                                            parts_shown)
            if not differing:
                continue
            any_diff = True
            print(f"  {scope} dump, first differing frame {frame} of {frames[0]}..{frames[-1]}: {differing} parts", file=out)
            for line in lines:
                print(f"    {line}", file=out)
            break
        else:
            print(f"  {scope} dumps equal over frames {frames[0]}..{frames[-1]} ({len(frames)} frames)", file=out)
    return any_diff


def main(argv, out=sys.stdout):
    ap = argparse.ArgumentParser(prog="refdiff.py", description=__doc__.split("\n\n")[0])
    ap.add_argument("a")
    ap.add_argument("b")
    ap.add_argument("--local", action="store_true", help="fail on Local-scope differences too")
    ap.add_argument("--dumps-a")
    ap.add_argument("--dumps-b")
    ap.add_argument("--parts", type=int, default=12, help="parts listed per section (default 12)")
    try:
        args = ap.parse_args(argv)
    except SystemExit:
        return 2
    if bool(args.dumps_a) != bool(args.dumps_b):
        print("refdiff.py: --dumps-a and --dumps-b go together", file=sys.stderr)
        return 2
    try:
        ra, rb = records(args.a), records(args.b)
        if pathlib.Path(args.a).is_file() and pathlib.Path(args.b).is_file():
            rb = {n: rb.popitem()[1] for n in ra}  # two files: compared whatever their battles (a rematch against a first)
        battles = sorted(ra.keys() & rb.keys())
        diffs = [compare(n, parse_record(ra[n]), parse_record(rb[n])) for n in battles]
    except (OSError, RecordError) as e:
        print(f"refdiff.py: {e}", file=sys.stderr)
        return 2
    for d in diffs:
        report(d, out, args.parts)
        if args.dumps_a:
            dump_report(d.battle, args.dumps_a, args.dumps_b, out, args.parts)
    compared = sum(d.compared for d in diffs)
    not_same = next((d for d in diffs if d.inputs.first is not None), None)
    failed = next((d for d in diffs if d.failed(args.local)), None)
    if compared == 0:
        print("RESULT NOT COMPARABLE: no frame in both records", file=out)
        return 3
    if not_same:
        print(f"RESULT NOT COMPARABLE: the inputs differ (battle {not_same.battle} frame {not_same.inputs.first}): "
              "not the same battle", file=out)
        return 3
    if failed:
        firsts = [f for f in [failed.scopes["P"].first] + [failed.sim[k].first for k in SIM_FIELDS] if f is not None]
        if args.local and failed.scopes["L"].first is not None:
            firsts.append(failed.scopes["L"].first)
        print(f"RESULT DIFFERENT: battle {failed.battle}, first at frame {min(firsts)}; {compared} frames compared", file=out)
        return 1
    print(f"RESULT EQUAL: {compared} frames compared in {len(diffs)} battle(s)"
          f"{'' if args.local else ' (peers, stream, clock, ignored)'}", file=out)
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
