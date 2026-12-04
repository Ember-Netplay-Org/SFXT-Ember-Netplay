#!/usr/bin/env python3
"""Two copies' battle sounds under rollback, from their sfxt.logs (SFXT_LAB_SOUND=1, SFXT_PRESENT_PROBE=1).

usage: python -I tools/sound-pair.py <a.log> <b.log>

Per battle, each copy's REAL sound starts: the sound module's audit line "sound: real H follows stub S of frame F (cat C
a A b B), started at ..." the first time a real handle H appears. A start is keyed by the stub's frame and the sound
(F, C, A, B): both copies play both sides' sounds from the same confirmed inputs, so the confirmed keys must be the same
on both. Reported per battle and copy:
  starts        real starts
  twice         keys started more often on this copy than on the other (a sound started again, e.g. by a replay;
                a sound the game itself plays twice in one frame is twice on both and not counted)
  refollowed    a playing real sound moved to another stub by a rollback (not a restart: the same handle)
  only here     keys the other copy never started: a sound of a predicted frame the replay took back (its real sound is
                stopped: the tally's "taken back"), or one the other copy missed
  near rollback "only here" keys whose frame lies within a rollback of this copy (loaded L .. replayed to T): the
                misprediction's own sounds
and the rollback depths (T - L) of the copy, from the probe's lines. Standard library only.
"""
import re
import sys
from collections import Counter

FOLLOW = re.compile(r"^sound: real ([0-9a-f]{8}) follows stub ([0-9a-f]{8}) of frame (-?\d+) \(cat (\d+) a (-?\d+) b (-?\d+)\)")
ROLLBACK = re.compile(r"^rollback: present \d+: shown (-?\d+) -> loaded (-?\d+), replayed \d+ to (-?\d+)")
BATTLE_END = re.compile(r"^netplay: battle over:")
TALLY = re.compile(r"^sound: (.*?): (\d+) stub plays .*?(\d+) real starts .*?(\d+) taken back by a rollback")


class Battle:
    def __init__(self):
        self.handles = {}          # handle -> (stub, frame)
        self.starts = Counter()    # (frame, cat, a, b) -> real starts
        self.refollowed = 0
        self.rollbacks = []        # (loaded, to)
        self.tally = ""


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


def main(argv):
    if len(argv) != 3:
        print(__doc__)
        return 2
    a, b = read(argv[1]), read(argv[2])
    print(f"battles: A {len(a)}, B {len(b)}")
    for i, (x, y) in enumerate(zip(a, b), 1):
        print(f"battle {i}:")
        for name, me, other in (("A", x, y), ("B", y, x)):
            only = [k for k in me.starts if k not in other.starts]
            only_near = [k for k in only if near(k[0], me.rollbacks)]
            twice = [k for k, n in me.starts.items() if n > other.starts.get(k, 0)]  # more starts here than there
            print(f"  {name}: starts {sum(me.starts.values())} ({len(me.starts)} keys), twice {len(twice)}, refollowed {me.refollowed}, "
                  f"only here {len(only)} (near a rollback {len(only_near)}), rollback depths {depths(me.rollbacks)}")
            for k in sorted(twice)[:8]:
                print(f"    started more often here: frame {k[0]} cat {k[1]} a {k[2]} b {k[3]} x{me.starts[k]} (there x{other.starts.get(k, 0)}),"
                      f" {'within' if near(k[0], me.rollbacks) else 'outside'} a rollback of this copy")
            for k in sorted(set(only) - set(only_near))[:8]:
                print(f"    only here, no rollback near: frame {k[0]} cat {k[1]} a {k[2]} b {k[3]}")
            if me.tally:
                print(f"    {me.tally[:240]}")
        common = sum(1 for k in x.starts if k in y.starts)
        print(f"  keys on both: {common}")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
