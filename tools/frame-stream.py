#!/usr/bin/env python3
"""Reads a developer frame stream (SFXT_GRAB `stream`, src/sfxt/DevGrab.hxx) and finds pictures that go back.

    frame-stream.py <name>.frames [--log sfxt.log] [--out DIR] [--pngs] [--first N --count M]

For every frame i it measures the mean absolute difference of the grey picture (shrunk to 160 wide) to its predecessor
(d1) and to the frames 2..8 before it. A frame that matches the frame k back clearly better than its predecessor
(d_k < RATIO * d1, d1 above the noise floor) is a k-frame jump back: the picture showed something older again. A frame
equal to its predecessor (d1 at the noise floor) is a repeat. With --log the probe's lines (src/lab/PresentProbe.hxx:
"rollback: present P ...", "present: ...") and the session's "hitch: frame F" lines are lined up by present and by battle
frame. Writes <out>/table.tsv (one row per frame), <out>/events.tsv (jumps, repeats, frames with a rollback) and, with
--pngs, each event's frame and its two predecessors as PNGs (and every frame of --first/--count, for picture checks).
"""
import argparse
import os
import re
import struct
import sys

import numpy as np
from PIL import Image

HEADER = struct.Struct("<IiiHHqq")
RATIO = 0.6
NOISE = 0.15  # grey levels: below this two frames are the same picture
BACK = 8


def read_frames(path):
    with open(path, "rb") as f:
        if f.read(8) != b"SFXTFRM1":
            sys.exit(f"{path}: not a frame stream")
        while True:
            head = f.read(HEADER.size)
            if len(head) < HEADER.size:
                return
            present, shown, clock, w, h, qpc, freq = HEADER.unpack(head)
            pixels = f.read(w * h * 3)
            if len(pixels) < w * h * 3:
                return
            yield present, shown, clock, qpc / freq * 1000.0, np.frombuffer(pixels, np.uint8).reshape(h, w, 3)


def grey_small(rgb):
    h, w, _ = rgb.shape
    f = max(1, w // 160)
    g = rgb[: h // f * f, : w // f * f].astype(np.float32).mean(axis=2)
    return g.reshape(h // f, f, w // f, f).mean(axis=(1, 3))


def read_log(path):
    rollbacks, notes, hitches = {}, {}, {}
    for line in open(path, encoding="utf-8", errors="replace"):
        m = re.search(r"rollback: present (\d+): (.*)", line)
        if m:
            rollbacks[int(m.group(1))] = m.group(2).strip()
            continue
        m = re.search(r"present: .*present (\d+)", line)
        if m:
            notes[int(m.group(1))] = line.split("present: ", 1)[1].strip()
            continue
        m = re.search(r"hitch: frame (\d+): (.*)", line)
        if m:
            hitches[int(m.group(1))] = m.group(2).strip()[:120]
    return rollbacks, notes, hitches


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("frames")
    ap.add_argument("--log")
    ap.add_argument("--out", default="frame-stream-out")
    ap.add_argument("--pngs", action="store_true")
    ap.add_argument("--first", type=int, default=-1, help="present number of the first frame to write as PNG")
    ap.add_argument("--count", type=int, default=0)
    a = ap.parse_args()
    os.makedirs(a.out, exist_ok=True)
    rollbacks, notes, hitches = read_log(a.log) if a.log else ({}, {}, {})

    rows, events = [], []
    history = []  # (present, shown, small grey, rgb) of the last BACK + 1 frames
    last_ms = None
    for present, shown, clock, ms, rgb in read_frames(a.frames):
        small = grey_small(rgb)
        d = [float(np.abs(small - h[2]).mean()) for h in reversed(history)]  # d[0]: predecessor
        interval = ms - last_ms if last_ms is not None else 0.0
        last_ms = ms
        kind, k_best, d_best = "", 0, 0.0
        if d:
            if d[0] < NOISE:
                kind = "repeat"
            elif len(d) > 1:
                k = int(np.argmin(d[1:])) + 2
                if d[k - 1] < RATIO * d[0]:
                    kind, k_best, d_best = "back", k, d[k - 1]
        rb = rollbacks.get(present, "")
        rows.append((present, shown, clock, f"{ms:.2f}", f"{interval:.2f}", f"{d[0]:.2f}" if d else "", kind, k_best, f"{d_best:.2f}", rb[:160]))
        if kind or rb or present in notes:
            events.append((present, shown, kind, k_best, f"{d[0]:.2f}" if d else "", f"{d_best:.2f}", rb, notes.get(present, ""), hitches.get(shown, "")))
            if a.pngs and kind:
                for j, h in enumerate(history[-2:]):
                    Image.fromarray(h[3]).save(os.path.join(a.out, f"{present}-{kind}{k_best}-prev{2 - j}-p{h[0]}-f{h[1]}.png"))
                Image.fromarray(rgb).save(os.path.join(a.out, f"{present}-{kind}{k_best}-f{shown}.png"))
        if a.first >= 0 and a.first <= present < a.first + a.count:
            Image.fromarray(rgb).save(os.path.join(a.out, f"seq-{present}-f{shown}.png"))
        history.append((present, shown, small, rgb))
        del history[:-(BACK + 1)]

    with open(os.path.join(a.out, "table.tsv"), "w") as t:
        t.write("present\tshown\tclock\tms\tinterval\td1\tkind\tk\tdk\trollback\n")
        for r in rows:
            t.write("\t".join(map(str, r)) + "\n")
    with open(os.path.join(a.out, "events.tsv"), "w") as t:
        t.write("present\tshown\tkind\tk\td1\tdk\trollback\tprobe\thitch\n")
        for e in events:
            t.write("\t".join(map(str, e)) + "\n")
    backs = [e for e in events if e[2] == "back"]
    repeats = [e for e in events if e[2] == "repeat"]
    with_rb = [e for e in backs if e[6]]
    shown_back = sum(1 for i in range(1, len(rows)) if rows[i][1] >= 0 and rows[i - 1][1] >= 0 and rows[i][1] < rows[i - 1][1])
    intervals = sorted(float(r[4]) for r in rows[1:])
    p = lambda q: intervals[min(len(intervals) - 1, int(q * len(intervals)))] if intervals else 0
    print(f"{len(rows)} frames; picture went back {len(backs)} times ({len(with_rb)} on a frame with a rollback line), "
          f"repeated {len(repeats)}; shown frame tag went back {shown_back}; rollback lines in the window "
          f"{sum(1 for r in rows if r[9])}; grab interval p50 {p(0.5):.1f} p99 {p(0.99):.1f} max {intervals[-1] if intervals else 0:.1f} ms")
    for e in backs[:30]:
        print("  back", e[:6], e[6][:100])


if __name__ == "__main__":
    main()
