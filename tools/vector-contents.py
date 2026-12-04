#!/usr/bin/env python3
"""Decodes the "<class> vectors #n" parts of state and frame dumps into each memento vector's elements.

A vectors part (src/battle/BattleImages.cxx SaveImage::Contents) is the VectorDigest table, {offset u32, bytes u32,
hash u64} per vector in the mask row's order (src/game/battle/HashMasks.cxx), then the vectors' element bytes back to
back in the same order, of which a dump keeps what the hash read. So a synctest's "vectors #0: +0x88..+0x90" is the
hash in the table's ninth row, and "+0x25C" an element byte past the table. Only whole parts decode: Local dumps and
a synctest's state dumps (a Peers dump leaves heap pointers out; refdiff.py --dumps compares those byte by byte).

Usage:
  vector-contents.py show DUMP              every vector that holds elements: class #n, memento offset, its words
  vector-contents.py diff DUMP_A DUMP_B     the words that differ between two dumps of one frame (a first play and its
                                            replay: state-<frame>-first/-replayed.txt; two machines: ref-*-local.txt)
Dumps: lab/StateDump (SFXT_LAB_BYTES, a synctest's stop) and lab/FrameRecord (SFXT_LAB_FRAME_DUMPS).
"""
import re
import struct
import sys
from collections import defaultdict

LINE = re.compile(r"^(.+ vectors) #(\d+) \+0x([0-9A-Fa-f]+) ([0-9a-f]+)$")
DIGEST = struct.Struct("<IIQ")


def parts(path):
    """{(part name, ordinal): {offset: kept bytes}} of every vectors part in a dump."""
    chunks = defaultdict(dict)
    with open(path, encoding="utf-8", errors="replace") as f:
        for line in f:
            m = LINE.match(line.rstrip("\n"))
            if m:
                chunks[(m.group(1), int(m.group(2)))][int(m.group(3), 16)] = bytes.fromhex(m.group(4))
    return chunks


def vectors(kept):
    """[(memento offset, element bytes)] of one vectors part kept whole; [] for a part with bytes left out. The table
    has as many rows as make its rows and the elements they count end where the part ends."""
    if not kept:
        return []
    data = b"".join(kept[o] for o in sorted(kept))
    if sorted(kept) != [sum(len(kept[q]) for q in sorted(kept) if q < o) for o in sorted(kept)]:
        return []  # holes: a Peers dump, which leaves heap pointers out
    rows = []
    for at in range(0, len(data) - DIGEST.size + 1, DIGEST.size):
        offset, size, _ = DIGEST.unpack_from(data, at)
        rows.append((offset, size))
        end = at + DIGEST.size + sum(s for _, s in rows)
        if end == len(data):
            break
        if end > len(data):
            return []
    result, at = [], DIGEST.size * len(rows)
    for offset, size in rows:
        result.append((offset, data[at:at + size]))
        at += size
    return result


def words(element):
    return [int.from_bytes(element[i:i + 4], "little") for i in range(0, len(element) - len(element) % 4, 4)]


def text(word):
    return f"{word:08x}"


def show(path):
    for (name, ordinal), kept in sorted(parts(path).items()):
        for offset, element in vectors(kept):
            if element:
                print(f"{name} #{ordinal} +0x{offset:X} ({len(element)} bytes): " + " ".join(map(text, words(element))))


def diff(path_a, path_b):
    a, b = parts(path_a), parts(path_b)
    for key in sorted(set(a) | set(b)):
        va, vb = dict(vectors(a.get(key, {}))), dict(vectors(b.get(key, {})))
        for offset in sorted(set(va) | set(vb)):
            ea, eb = va.get(offset, []), vb.get(offset, [])
            if ea == eb:
                continue
            where = f"{key[0]} #{key[1]} +0x{offset:X}"
            if len(ea) != len(eb):
                print(f"{where}: {len(ea)} / {len(eb)} bytes")
                continue
            pairs = [f"+0x{4 * i:X} {text(x)}/{text(y)}" for i, (x, y) in enumerate(zip(words(ea), words(eb))) if x != y]
            print(f"{where} ({len(ea)} bytes): " + " ".join(pairs))


def main(argv):
    if len(argv) == 3 and argv[1] == "show":
        show(argv[2])
    elif len(argv) == 4 and argv[1] == "diff":
        diff(argv[2], argv[3])
    else:
        print(__doc__, file=sys.stderr)
        return 2
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
