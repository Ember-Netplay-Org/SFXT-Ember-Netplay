#!/usr/bin/env python3
"""Checks every address of the battle address table against an SFTK.exe.

usage: python -I tools/check_addresses.py <exe> <steam|community>

The table is src/game/BattleAddresses.inc (the same file the C++ table is built from) plus
src/game/MementoTable.inc or MementoTable.Community.inc. Each row says what to verify:

  CODE    the function sits in an executable section and starts with the row's signature
          (?? = a byte that differs between the builds or is relocated)
  VTABLE  the vftable sits in read-only initialized data, its RTTI type descriptor (through the complete object
          locator at vftable - 4) has the row's name, and its first two slots point into code
  DATA    the global lies in a writable section
  OFFSET  a field offset inside an engine object: no exe can show it, so it is only counted (layout)
  memento the same as VTABLE, the RTTI name made from the table's class comment

A row whose VA for the build is 0 is absent there and only counted. The exe must be unpacked (a packed exe's code is
encrypted: the signatures fail). Exit code 0 when every present row passes, 1 otherwise. Standard library only.
"""
import re
import struct
import sys
from pathlib import Path

EXEC, WRITE, DISCARD = 0x20000000, 0x80000000, 0x02000000
LINK_TIMES = {"steam": 0x515E967B, "community": 0x515E88D7}
SLOTS_IN_CODE = 2
SRC_GAME = Path(__file__).resolve().parent.parent / "src" / "game"
ROW = re.compile(r'^(CODE|VTABLE|DATA|OFFSET)\((\w+), (\w+), (0x[0-9A-Fa-f]+), (0x[0-9A-Fa-f]+)(?:, "([^"]*)")?\)\s*$')
MEMENTO = re.compile(r'^\s*\{(0x[0-9A-Fa-f]+), 0x[0-9A-Fa-f]+\},\s*// (.+)$')


class Image:
    """The sections of a PE file, and reads by virtual address at its preferred base."""

    def __init__(self, path):
        self.data = Path(path).read_bytes()
        pe = struct.unpack_from("<I", self.data, 0x3C)[0]
        if self.data[pe:pe + 4] != b"PE\0\0":
            raise SystemExit(f"{path}: not a PE file")
        count, self.link_time = struct.unpack_from("<HI", self.data, pe + 6)
        optional_size = struct.unpack_from("<H", self.data, pe + 20)[0]
        self.base = struct.unpack_from("<I", self.data, pe + 24 + 28)[0]
        table = pe + 24 + optional_size
        self.sections = []
        for i in range(count):
            name, vsize, rva, rsize, raw, _, _, _, _, flags = struct.unpack_from("<8sIIIIIIHHI", self.data, table + 40 * i)
            self.sections.append((name.rstrip(b"\0").decode(), rva, max(vsize, rsize), raw, rsize, flags))

    def section(self, va):
        rva = va - self.base
        return next((s for s in self.sections if s[1] <= rva < s[1] + s[2]), None)

    def read(self, va, size):
        section = self.section(va)
        if section is None or va - self.base - section[1] + size > section[4]:
            return None
        offset = section[3] + va - self.base - section[1]
        return self.data[offset:offset + size]

    def dword(self, va):
        raw = self.read(va, 4)
        return None if raw is None else struct.unpack("<I", raw)[0]

    def in_code(self, va):
        section = self.section(va)
        return section is not None and bool(section[5] & EXEC)

    def rtti_name(self, vftable):
        locator = self.dword(vftable - 4)
        descriptor = self.dword(locator + 12) if locator else None
        raw = self.read(descriptor + 8, 200) if descriptor else None
        return None if raw is None else raw.split(b"\0")[0].decode("latin1")


def check_code(image, va, signature):
    if not image.in_code(va):
        return "not in an executable section"
    wanted = [None if token == "??" else int(token, 16) for token in signature.split()]
    found = image.read(va, len(wanted))
    if found is None:
        return "signature runs out of the section"
    bad = [i for i, want in enumerate(wanted) if want is not None and found[i] != want]
    if bad:
        return "bytes differ at +%s: file has %s" % (",".join(map(str, bad[:6])), found[:len(wanted)].hex(" "))
    return None


def check_vtable(image, va, name):
    section = image.section(va)
    if section is None or section[5] & (EXEC | WRITE):
        return "not in read-only data"
    found = image.rtti_name(va)
    if found != name:
        return f"RTTI name is {found}, wanted {name}"
    for slot in range(SLOTS_IN_CODE):
        target = image.dword(va + 4 * slot)
        if target is None or not image.in_code(target):
            return f"slot {slot} ({target and hex(target)}) does not point into code"
    return None


def check_data(image, va):
    section = image.section(va)
    return None if section is not None and section[5] & WRITE else "not in a writable section"


def class_to_rtti(cpp_name):
    return ".?AV" + "@".join(reversed(cpp_name.split("::"))) + "@@"


def table_rows(column):
    """(label, kind, va, verify) for each row of both files; column 0 = Steam, 1 = Community."""
    rows = []
    for line in (SRC_GAME / "BattleAddresses.inc").read_text().splitlines():
        m = ROW.match(line)
        if m:
            kind, group, field, steam, community, verify = m.groups()
            rows.append((f"{group}.{field}", kind, int((steam, community)[column], 16), verify))
    memento_file = ("MementoTable.inc", "MementoTable.Community.inc")[column]
    for line in (SRC_GAME / memento_file).read_text().splitlines():
        m = MEMENTO.match(line)
        if m:
            cpp = m.group(2).strip()
            # The first row is the interface itself, a class template: its name is not worth spelling out.
            rows.append((f"memento {cpp}", "MEMENTO", int(m.group(1), 16), None if "<" in cpp else class_to_rtti(cpp)))
    return rows


def main(argv):
    if len(argv) != 3 or argv[2].lower() not in LINK_TIMES:
        raise SystemExit(__doc__)
    sys.stdout.reconfigure(errors="backslashreplace")  # a wrong address can name garbage
    build = argv[2].lower()
    image = Image(argv[1])
    column = list(LINK_TIMES).index(build)
    failures, checked, absent, layout = [], 0, 0, 0
    if image.link_time != LINK_TIMES[build]:
        failures.append(("exe", f"link time is {image.link_time:#x}, the {build} build is {LINK_TIMES[build]:#x}"))
    for label, kind, va, verify in table_rows(column):
        if va == 0:
            absent += 1
            continue
        if kind == "OFFSET":
            layout += 1
            continue
        checked += 1
        if kind == "CODE":
            problem = check_code(image, va, verify)
        elif kind == "DATA":
            problem = check_data(image, va)
        elif verify is None:  # the template row: only that it is a vftable at all
            problem = check_vtable(image, va, image.rtti_name(va)) if image.rtti_name(va) else "no RTTI"
        else:
            problem = check_vtable(image, va, verify)
        if problem:
            failures.append((f"{label} {va:#x}", problem))
    for what, problem in failures:
        print(f"FAIL {what}: {problem}")
    print(f"{build}: checked {checked}, passed {checked - len([f for f in failures if f[0] != 'exe'])}, "
          f"failed {len(failures)}, absent {absent}, layout offsets (unchecked) {layout}")
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
