#!/usr/bin/env python3
"""Two copies' view director (the battle camera) per shown frame, from SFXT_PRESENT_PROBE=2's view-<n>.bin dumps
(src/lab/PresentProbe.hxx): which dwords of the object differ between the copies for the same battle frame, while every
confirmed checkpoint is equal. Pointers differ by nature (each process has its own heap), so a dword is reported only when
both copies hold a plain float there (finite, magnitude under 1e6) on at least half of the frames compared.

    view-diff.py a/view-1.bin b/view-1.bin [--from F --to F] [--show N]
"""
import argparse
import math
import struct


def read(path):
    frames = {}
    with open(path, "rb") as f:
        while True:
            head = f.read(12)
            if len(head) < 12:
                return frames
            shown, present, size = struct.unpack("<iII", head)
            data = f.read(size)
            if shown >= 0 and len(data) == size:
                frames[shown] = data  # a frame shown twice: the later


def plain(x):
    return math.isfinite(x) and abs(x) < 1e6


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("a")
    ap.add_argument("b")
    ap.add_argument("--from", dest="first", type=int, default=0)
    ap.add_argument("--to", dest="last", type=int, default=1 << 30)
    ap.add_argument("--show", type=int, default=24)
    x = ap.parse_args()
    a, b = read(x.a), read(x.b)
    common = [f for f in sorted(set(a) & set(b)) if x.first <= f <= x.last]
    stats = {}
    for f in common:
        da, db = a[f], b[f]
        n = min(len(da), len(db)) // 4
        fa = struct.unpack(f"<{n}f", da[: n * 4])
        fb = struct.unpack(f"<{n}f", db[: n * 4])
        ia = struct.unpack(f"<{n}I", da[: n * 4])
        ib = struct.unpack(f"<{n}I", db[: n * 4])
        for i in range(n):
            s = stats.setdefault(i * 4, [0, 0, 0.0, None])  # plain frames, differing frames, largest, first differing frame
            if plain(fa[i]) and plain(fb[i]):
                s[0] += 1
                if ia[i] != ib[i]:
                    s[1] += 1
                    s[2] = max(s[2], abs(fa[i] - fb[i]))
                    if s[3] is None:
                        s[3] = f
    rows = [(off, s) for off, s in stats.items() if s[0] >= len(common) // 2 and s[1]]
    rows.sort(key=lambda r: -r[1][2])
    print(f"{len(common)} frames on both copies; {len(rows)} float dwords differ somewhere")
    for off, (n, d, largest, first) in rows[: x.show]:
        print(f"  +0x{off:03X}: differs on {d} of {n} frames, largest {largest:.4f}, first at frame {first}")


if __name__ == "__main__":
    main()
