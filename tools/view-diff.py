#!/usr/bin/env python3
"""Two copies' view director (the battle camera) per shown frame, from SFXT_PRESENT_PROBE=2's view-<n>.bin dumps
(src/lab/PresentProbe.hxx): which float words of its memento (or of its object) differ between the copies for the same
battle frame. With a reference pair (a run where the copies' pictures agree, e.g. delay 2), only the words equal there on
98% of the frames are judged, so heap pointers and per-process words drop out.

    view-diff.py a/view-1.bin b/view-1.bin [--ref ra/view-1.bin rb/view-1.bin] [--object] [--show N]
"""
import argparse
import math
import struct


def read(path, part):
    frames = {}
    with open(path, "rb") as f:
        while True:
            head = f.read(16)
            if len(head) < 16:
                return frames
            shown, present, memento, size = struct.unpack("<iIII", head)
            m = f.read(memento)
            o = f.read(size)
            data = o if part == "object" else m
            if shown >= 0 and len(data) >= 16:
                frames[shown] = data  # a frame shown twice: the later


def words(data):
    n = len(data) // 4
    return struct.unpack(f"<{n}I", data[: n * 4]), struct.unpack(f"<{n}f", data[: n * 4])


def equal_rates(a, b):
    common = sorted(set(a) & set(b))
    n = min(min(len(a[f]), len(b[f])) for f in common) // 4
    equal = [0] * n
    for f in common:
        ia, _ = words(a[f])
        ib, _ = words(b[f])
        for i in range(n):
            equal[i] += ia[i] == ib[i]
    return common, n, [e / len(common) for e in equal]


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("a")
    ap.add_argument("b")
    ap.add_argument("--ref", nargs=2)
    ap.add_argument("--object", action="store_true", help="the director's object bytes instead of its memento")
    ap.add_argument("--show", type=int, default=30)
    x = ap.parse_args()
    part = "object" if x.object else "memento"
    a, b = read(x.a, part), read(x.b, part)
    common, n, rate = equal_rates(a, b)
    judged = range(n)
    if x.ref:
        _, n0, rate0 = equal_rates(read(x.ref[0], part), read(x.ref[1], part))
        judged = [i for i in range(min(n, n0)) if rate0[i] >= 0.98]
    print(f"{part}: {n * 4} bytes, {len(common)} frames on both copies, {len(judged)} words judged")
    rows = []
    for i in judged:
        if rate[i] >= 0.999:
            continue
        largest, first = 0.0, None
        for f in common:
            ia, fa = words(a[f])
            ib, fb = words(b[f])
            if ia[i] != ib[i]:
                first = f if first is None else first
                if math.isfinite(fa[i]) and math.isfinite(fb[i]) and abs(fa[i]) < 1e6 and abs(fb[i]) < 1e6:
                    largest = max(largest, abs(fa[i] - fb[i]))
        rows.append((i * 4, rate[i], largest, first))
    rows.sort(key=lambda r: (-r[2], r[1]))
    for off, r, largest, first in rows[: x.show]:
        print(f"  +0x{off:03X}: equal on {r * 100:.0f}% of frames, largest float difference {largest:.4f}, first differs at frame {first}")


if __name__ == "__main__":
    main()
