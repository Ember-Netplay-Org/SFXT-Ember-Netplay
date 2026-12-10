#!/usr/bin/env python3
"""Pairs both players' SFxT desync reports of one checkpoint and names the hashed bytes that differ
(docs/design/EMBER_DETERMINISM.md section 11).

A report's log carries, after the part sums, this copy's hashed bytes of the parts whose sums differ
(src/ember/SfxtDesyncReport.hxx, BytesDetail): the heading "# sfxt state dump: frame <checkpoint>, peers", then one
line per hashed byte range (src/battle/DumpLines.hxx). Both players' reports of one desync carry the same parts at the
same checkpoint; this lines them up by part, entry and offset and names the differing byte runs, both sides' bytes shown.

Usage:
  desyncpair.py A B [--parts N]
A and B: a Bugsink event as JSON (its extra.logs["sfxt.log"]), the file the game spools for the launcher
(<settings>/desync-reports/*.desync.json: its "comment" and "detail"), or the report's text.

A report's own note on what it left out (bytes past its save's room or the report's) is shown with it. One side may hold
no entry of a differing part (an object only the other copy has): that entry shows as "only in A".

Exit: 0 the bytes agree; 1 some bytes differ; 3 nothing to compare (a file is no desync report, a report's save was
gone, or neither kept a line of a differing part) or the two are not of one match and checkpoint; 2 bad usage or a file
that cannot be read.
"""
import argparse
import json
import os
import re
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import refdiff  # noqa: E402
import sfxtlog  # noqa: E402

HEADING = re.compile(r"^# sfxt state dump: frame (-?\d+), peers$")
TITLE = re.compile(r"^SFxT desync.*?(?: match (\S+))?$")


class Report:
    def __init__(self, path):
        self.path = path
        text = report_text(path)
        lines = text.splitlines()
        self.title = next((line for line in lines if TITLE.match(line)), None)
        m = TITLE.match(self.title) if self.title else None
        self.match = m[1] if m else None
        self.checkpoint = None  # the dump's frame; None: the report carries no bytes
        self.lines = []
        self.note = None        # "(... left out ...)" after the lines
        for i, line in enumerate(lines):
            heading = HEADING.match(line)
            if not heading:
                continue
            self.checkpoint = int(heading[1])
            for body in lines[i + 1:]:
                dump = sfxtlog.dump_line(body)
                if not dump:
                    if body.startswith("(") and body.endswith(")"):
                        self.note = body
                    break
                self.lines.append(dump)
            break
        self.parts = refdiff.dump_parts(self.lines)


def report_text(path):
    """The report's text: a Bugsink event's sfxt.log, a spool file's comment and detail, or the file as it is."""
    with open(path, encoding="utf-8", errors="replace") as f:
        raw = f.read()
    try:
        value = json.loads(raw)
    except ValueError:
        return raw
    if not isinstance(value, dict):
        return raw
    if "detail" in value:
        return f"{value.get('comment', '')}\n\n{value['detail']}"
    logs = (value.get("extra") or {}).get("logs") or {}
    return logs.get("sfxt.log") or (value.get("extra") or {}).get("comment") or raw


def main(argv, out=sys.stdout):
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("a")
    ap.add_argument("b")
    ap.add_argument("--parts", type=int, default=24, help="differing entries shown (24)")
    args = ap.parse_args(argv)
    try:
        a, b = Report(args.a), Report(args.b)
    except OSError as e:
        print(f"desyncpair.py: {e}", file=sys.stderr)
        return 2
    for name, r in (("A", a), ("B", b)):
        print(f"{name}: {r.title or 'no SFxT desync title'} ({r.path})", file=out)
        if r.note:
            print(f"   {name} says {r.note}", file=out)
    for name, r in (("A", a), ("B", b)):
        if r.title is None:
            print(f"{name} is no SFxT desync report", file=out)
            return 3
        if r.checkpoint is None:
            print(f"{name} carries no hashed bytes", file=out)
            return 3
    if a.match != b.match:
        print(f"not one match: {a.match} and {b.match}", file=out)
        return 3
    if a.checkpoint != b.checkpoint:
        print(f"not one checkpoint: {a.checkpoint} and {b.checkpoint}", file=out)
        return 3
    if not a.parts and not b.parts:
        print(f"checkpoint {a.checkpoint}: neither report kept a line of a differing part", file=out)
        return 3
    entries, differing, lines = refdiff.dump_diff(a.parts, b.parts, args.parts)
    print(f"checkpoint {a.checkpoint}: {entries} entries, {differing} differ", file=out)
    for line in lines:
        print(f"  {line}", file=out)
    return 1 if differing else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
