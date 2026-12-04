#!/usr/bin/env python3
"""Two copies' battle sounds under rollback, from their sfxt.logs (SFXT_LAB_SOUND=1, SFXT_PRESENT_PROBE=1).

usage: python -I tools/sound-pair.py <a.log> <b.log>

Per battle, each copy's REAL sound starts: the sound module's audit line "sound: real H follows stub S of frame F (cat C
a A b B), started at ..." the first time a real handle H appears. A start is keyed by the stub's frame and the sound
(F, C, A, B): both copies play both sides' sounds from the same confirmed inputs, so the confirmed keys must be the same
on both. Reported per battle and copy:
  starts        real starts
  more here     keys started more often on this copy than on the other (a sound the game itself plays twice in one
                frame is twice on both and not counted), each classed by kind() below: a predicted frame's sound, a
                stub the game cut inside the other copy's rollback window, or a defect (a restart, a missing sound)
  refollowed    a playing real sound moved to another stub by a rollback (not a restart: the same handle)
and the rollback depths (T - L) of the copy, from the probe's lines; the last line is the defects of all battles.
The stubs' plays and the game's stops come from the "sound: play stub ... -> H frame F" and "sound: stop stub ... handle
H frame G" lines. A sheet (a) is a sound bank's slot in each process,
so two copies may number the same bank apart (from a second battle on): each battle's sheets are matched first and the
pairing printed ("sheets numbered apart"). Standard library only.
"""
import copy
import re
import sys
from collections import Counter

MIN_VOTES = 5  # shared starts a sheet pairing needs before two copies' sheet numbers are taken as apart

FOLLOW = re.compile(r"^sound: real ([0-9a-f]{8}) follows stub ([0-9a-f]{8}) of frame (-?\d+) \(cat (\d+) a (-?\d+) b (-?\d+)\)")
ROLLBACK = re.compile(r"^rollback: present \d+: shown (-?\d+) -> loaded (-?\d+), replayed \d+ to (-?\d+)")
PLAY = re.compile(r"^sound: play stub(?:-resim)? actor \S+ cat (\d+) a (-?\d+) b (-?\d+) cue -?\d+ e -?\d+ -> ([0-9a-f]{8}) frame (-?\d+)")
STOP = re.compile(r"^sound: stop stub actor \S+ handle ([0-9a-f]{8}) frame (-?\d+)")
BATTLE_END = re.compile(r"^netplay: battle over:")
TALLY = re.compile(r"^sound: (.*?): (\d+) stub plays .*?(\d+) real starts .*?(\d+) taken back by a rollback")


class Battle:
    def __init__(self):
        self.handles = {}          # handle -> (stub, frame)
        self.starts = Counter()    # (frame, cat, a, b) -> real starts
        self.refollowed = 0
        self.rollbacks = []        # (loaded, to)
        self.tally = ""
        self.stubs = {}            # stub handle -> the (frame, cat, a, b) it was last played for
        self.cuts = {}             # (frame, cat, a, b) -> frames from the stub's play to the game's stop of it (shortest)


def read(path):
    battles, cur = [], Battle()
    with open(path, encoding="utf-8", errors="replace") as f:
        for line in f:
            line = line.rstrip("\r\n")
            m = FOLLOW.match(line)
            if m:
                handle, stub, frame = m.group(1), m.group(2), int(m.group(3))
                key = (frame, int(m.group(4)), int(m.group(5)), int(m.group(6)))
                if handle in cur.handles:
                    cur.refollowed += 1
                else:
                    cur.starts[key] += 1
                cur.handles[handle] = (stub, frame)
                continue
            m = PLAY.match(line)
            if m:
                cur.stubs[m.group(4)] = (int(m.group(5)), int(m.group(1)), int(m.group(2)), int(m.group(3)))
                continue
            m = STOP.match(line)
            if m and m.group(1) in cur.stubs:
                key = cur.stubs[m.group(1)]
                after = int(m.group(2)) - key[0]
                cur.cuts[key] = min(after, cur.cuts.get(key, after))
                continue
            m = ROLLBACK.match(line)
            if m:
                cur.rollbacks.append((int(m.group(2)), int(m.group(3))))
                continue
            m = TALLY.match(line)
            if m:
                (battles[-1] if battles and not cur.starts else cur).tally = line  # logged as the battle closes
            if BATTLE_END.match(line):
                battles.append(cur)
                cur = Battle()
    if cur.starts:
        battles.append(cur)
    return battles


def near(frame, rollbacks):
    return any(loaded <= frame <= to for loaded, to in rollbacks)


def depths(rollbacks):
    c = Counter(to - loaded for loaded, to in rollbacks)
    return " ".join(f"{d}:{n}" for d, n in sorted(c.items())) or "none"


def sheet_map(x, y):
    """A's sheet number -> B's for one battle. A sheet is a sound bank's slot in each process, given in the order the banks
    were loaded, so two copies can number the same bank apart (seen from a second battle on, after the first battle's
    banks stayed loaded on one copy). Greedily, by shared (frame, cat, b) starts, each of A's sheets takes one B sheet; a
    pairing other than a sheet with itself is kept only with at least MIN_VOTES shared starts and twice the sheet's own
    (identity) votes, and only when the kept pairings permute a set of sheets (so no two A sheets land on one number)."""
    votes = Counter()
    by_rest = {}
    for frame, cat, sheet, cue in y.starts:
        by_rest.setdefault((frame, cat, cue), set()).add(sheet)
    for frame, cat, sheet, cue in x.starts:
        for other in by_rest.get((frame, cat, cue), ()):
            votes[(sheet, other)] += 1
    best = {}
    for (mine, theirs), n in votes.most_common():
        if mine not in best and theirs not in best.values():
            best[mine] = theirs
    moved = {m: t for m, t in best.items()
             if m != t and votes[(m, t)] >= MIN_VOTES and votes[(m, t)] >= 2 * votes[(m, m)]}
    return moved if set(moved) == set(moved.values()) else {}


def remapped(battle, mapping):
    out = copy.copy(battle)
    out.starts = Counter()
    for (f, c, s, q), n in battle.starts.items():
        out.starts[(f, c, mapping.get(s, s), q)] += n
    out.cuts = {(f, c, mapping.get(s, s), q): n for (f, c, s, q), n in battle.cuts.items()}
    return out


def main(argv):
    if len(argv) != 3:
        print(__doc__)
        return 2
    a, b = read(argv[1]), read(argv[2])
    print(f"battles: A {len(a)}, B {len(b)}")
    defects = 0
    for i, (x, y) in enumerate(zip(a, b), 1):
        print(f"battle {i}:")
        mapping = sheet_map(x, y)
        if mapping:
            print(f"  sheets numbered apart (A -> B): {', '.join(f'{m} -> {t}' for m, t in sorted(mapping.items()))}")
            x = remapped(x, mapping)
        for name, me, other in (("A", x, y), ("B", y, x)):
            more = [k for k, n in me.starts.items() if n > other.starts.get(k, 0)]  # started more often here than there
            kinds = {k: kind(k, me, other) for k in more}
            count = Counter(kinds.values())
            defects += count["defect"]
            print(f"  {name}: starts {sum(me.starts.values())} ({len(me.starts)} keys), more here {len(more)}: predicted "
                  f"{count['predicted']}, cut inside a rollback window {count['cut']}, defects {count['defect']}; "
                  f"refollowed {me.refollowed}, rollback depths {depths(me.rollbacks)}")
            for k in sorted(k for k in more if kinds[k] == "defect")[:8]:
                print(f"    defect: frame {k[0]} cat {k[1]} a {k[2]} b {k[3]} started x{me.starts[k]} here, x{other.starts.get(k, 0)} there")
            if me.tally:
                print(f"    {me.tally[:240]}")
        common = sum(1 for k in x.starts if k in y.starts)
        print(f"  keys on both: {common}")
    print(f"defects: {defects}")
    return 0


def kind(key, me, other):
    """Why a sound key started more often on this copy than on the other:
      predicted  the other copy never started it and its frame lies within a rollback of this copy: a predicted frame's
                 sound, heard here before the replay took the frame back (SF4 Ember's SyncState rule hears it; at most a
                 few frames). A key both copies started, started again here, is a restart: a defect
      cut        the game itself played and stopped that stub on both copies, and on the other copy within its deepest
                 rollback: the other copy played the stub only inside a replay window, where no live stub claims a real
                 sound, so this copy heard it for a few frames and the other not at all (the same rule, working)
      defect     anything else"""
    if near(key[0], me.rollbacks) and not other.starts.get(key, 0):
        return "predicted"
    window = max((to - loaded for loaded, to in other.rollbacks), default=0)
    if key in me.cuts and key in other.cuts and other.cuts[key] <= window:
        return "cut"
    return "defect"


if __name__ == "__main__":
    sys.exit(main(sys.argv))
