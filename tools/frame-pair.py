#!/usr/bin/env python3
"""Lines up two copies' frame streams (SFXT_GRAB `stream`, tools/frame-stream.py) by the battle frame each shows and says
how alike the two pictures of each frame are: the same battle frame must look the same on both copies (fighters, camera,
effects), whatever each copy's window size.

    frame-pair.py a.frames b.frames [--out DIR] [--worst N] [--logs a.log b.log]

With --logs (the copies' sfxt.log with SFXT_PRESENT_PROBE lines) the frames either copy SHOWED PREDICTED are left out:
a frame F that a later rollback replayed (loaded L < F <= shown S) was drawn from a guess about the other player's input,
so it may differ legitimately; what is left must be equal, except the K.O. banner: the announcer's movie plays on each
copy's own clock, so from a K.O. to the next round's start the banner's phase may differ (EMBER_ROLLBACK_INGAME.md, the
tenth engineer's results).

Both pictures are shrunk to 320x180 grey; per frame the mean absolute difference, and the left and right halves' apart
(a camera that differs moves the whole picture: both halves differ; an effect differs in one place). Writes
<out>/pair.tsv and, for the N frames that differ most, a side-by-side PNG (A left, B right).
"""
import argparse
import os
import sys

import numpy as np
from PIL import Image

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import importlib.util
import sfxtlog  # noqa: E402

spec = importlib.util.spec_from_file_location("frame_stream", os.path.join(os.path.dirname(os.path.abspath(__file__)), "frame-stream.py"))
fs = importlib.util.module_from_spec(spec)
spec.loader.exec_module(fs)


def by_shown(path):
    frames = {}
    for present, shown, clock, ms, rgb in fs.read_frames(path):
        if shown >= 0:
            frames[shown] = rgb  # a frame shown twice: the later picture
    return frames


def predicted(log):
    """The frames this copy showed before a rollback corrected them. A rollback that loaded a frame before 0 is left
    out, as this tool has always read the lines."""
    out = set()
    for line in sfxtlog.read(log, sfxtlog.Rollback):
        if line.record.loaded >= 0:
            out.update(range(line.record.loaded + 1, line.record.shown + 1))
    return out


def small(rgb):
    return np.asarray(Image.fromarray(rgb).convert("L").resize((320, 180), Image.BILINEAR), np.float32)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("a")
    ap.add_argument("b")
    ap.add_argument("--out", default="frame-pair-out")
    ap.add_argument("--worst", type=int, default=12)
    ap.add_argument("--logs", nargs=2)
    x = ap.parse_args()
    os.makedirs(x.out, exist_ok=True)
    a, b = by_shown(x.a), by_shown(x.b)
    common = sorted(set(a) & set(b))
    if x.logs:
        guessed = predicted(x.logs[0]) | predicted(x.logs[1])
        print(f"{sum(1 for f in common if f in guessed)} frames left out: shown predicted on a copy")
        common = [f for f in common if f not in guessed]
    rows = []
    for f in common:
        d = np.abs(small(a[f]) - small(b[f]))
        rows.append((f, float(d.mean()), float(d[:, :160].mean()), float(d[:, 160:].mean()), float(np.percentile(d, 99))))
    with open(os.path.join(x.out, "pair.tsv"), "w") as t:
        t.write("frame\tmean\tleft\tright\tp99\n")
        for r in rows:
            t.write("%d\t%.2f\t%.2f\t%.2f\t%.1f\n" % r)
    means = np.array([r[1] for r in rows]) if rows else np.zeros(1)
    print(f"{len(common)} frames on both copies; mean difference p50 {np.percentile(means, 50):.2f}, p99 {np.percentile(means, 99):.2f}, "
          f"max {means.max():.2f} grey levels")
    for r in sorted(rows, key=lambda r: -r[1])[: x.worst]:
        f = r[0]
        h = 360
        ia = Image.fromarray(a[f]).resize((h * 16 // 9, h))
        ib = Image.fromarray(b[f]).resize((h * 16 // 9, h))
        out = Image.new("RGB", (ia.width * 2, h))
        out.paste(ia, (0, 0))
        out.paste(ib, (ia.width, 0))
        out.save(os.path.join(x.out, f"pair-f{f}-d{r[1]:.1f}.png"))
        print("  frame %d: mean %.2f left %.2f right %.2f p99 %.1f" % r)


if __name__ == "__main__":
    main()
