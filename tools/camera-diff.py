#!/usr/bin/env python3
"""The battle camera between two processes (docs/design/EMBER_DETERMINISM.md, the camera): which of its words differ, from
which frame and by how much.

Two reference runs of one lab battle, recorded with SFXT_LAB_FRAMES=2 (every entry's Local hash per frame) and state dumps
(SFXT_LAB_FRAME_DUMPS=<a>-<b>,...). The camera is View::Director's memento and the gap region E12 (the camera actor's
state and its three EmCameras), hashed whole in the Local scope, so the Local `e` lines say on which frames each camera
part differs and the Local dumps hold its bytes.

Usage: camera-diff.py A B          (two run folders: frames-1.txt and ref-1-<frame>-local.txt)
Prints, per camera part: the frames whose hashes differ (count, first); and per word of the dumped frames that differs:
its offset, how many dumped frames it differs in, the first, both values (hex and as a float) and the largest float
difference in units in the last place (ULP). Standard library only.
"""
import pathlib
import re
import struct
import sys

PARTS = ("View::Director", "E12 camera")
DUMP_LINE = re.compile(r"^(.+?) #(\d+) \+0x([0-9A-Fa-f]+) ([0-9a-f]*)$")


def entry_hashes(record):
    """{(part, ordinal): {frame: hash}} for the camera parts, from the Local e lines."""
    out = {}
    with open(record, encoding="utf-8", errors="replace") as f:
        for line in f:
            if not line.startswith("e ") or line.split(" ", 3)[2] != "L":
                continue
            fields = line.split()
            frame = int(fields[1])
            for token in fields[3:]:
                name, _, value = token.rpartition("=")
                part, _, ordinal = name.partition("#")
                part = part.replace("_", " ")
                if part in PARTS:
                    out.setdefault((part, int(ordinal.split("@")[0])), {})[frame] = value
    return out


def dump_words(path):
    """{(part, ordinal, offset): word bytes} for the camera parts of one Local dump."""
    words = {}
    for line in path.read_text(encoding="utf-8", errors="replace").splitlines():
        m = DUMP_LINE.match(line)
        if not m or m.group(1) not in PARTS:
            continue
        data = bytes.fromhex(m.group(4))
        base = int(m.group(3), 16)
        for i in range(0, len(data) - 3, 4):
            words[(m.group(1), int(m.group(2)), base + i)] = data[i:i + 4]
    return words


def as_float(word):
    return struct.unpack("<f", word)[0]


def ulps(a, b):
    ia, ib = struct.unpack("<i", a)[0], struct.unpack("<i", b)[0]
    ia = ia if ia >= 0 else -(ia & 0x7FFFFFFF)
    ib = ib if ib >= 0 else -(ib & 0x7FFFFFFF)
    return abs(ia - ib)


def main(argv):
    if len(argv) != 3:
        print(__doc__)
        return 2
    a, b = pathlib.Path(argv[1]), pathlib.Path(argv[2])
    ha, hb = entry_hashes(a / "frames-1.txt"), entry_hashes(b / "frames-1.txt")
    for key in sorted(set(ha) | set(hb)):
        fa, fb = ha.get(key, {}), hb.get(key, {})
        common = sorted(set(fa) & set(fb))
        differ = [f for f in common if fa[f] != fb[f]]
        print(f"{key[0]} #{key[1]}: {len(common)} frames, {len(differ)} differ" + (f", first {differ[0]}" if differ else ""))
    frames = sorted({int(m.group(1)) for p in a.glob("ref-1-*-local.txt") if (m := re.match(r"ref-1-(\d+)-local", p.name))}
                    & {int(m.group(1)) for p in b.glob("ref-1-*-local.txt") if (m := re.match(r"ref-1-(\d+)-local", p.name))})
    found = {}
    for frame in frames:
        wa, wb = dump_words(a / f"ref-1-{frame}-local.txt"), dump_words(b / f"ref-1-{frame}-local.txt")
        for key in sorted(set(wa) & set(wb)):
            if wa[key] != wb[key]:
                d = found.setdefault(key, {"frames": 0, "first": frame, "a": wa[key], "b": wb[key], "ulps": 0})
                d["frames"] += 1
                d["ulps"] = max(d["ulps"], ulps(wa[key], wb[key]))
    print(f"dumped frames compared: {len(frames)} ({frames[0] if frames else '-'}..{frames[-1] if frames else '-'})")
    for (part, ordinal, offset), d in sorted(found.items()):
        print(f"  {part} #{ordinal} +0x{offset:X}: {d['frames']} of {len(frames)} dumped frames, first {d['first']}: "
              f"{d['a'].hex()} / {d['b'].hex()} ({as_float(d['a']):.6g} / {as_float(d['b']):.6g}), max {d['ulps']} ULP")
    if not found:
        print("  no camera word differs in the dumped frames")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
