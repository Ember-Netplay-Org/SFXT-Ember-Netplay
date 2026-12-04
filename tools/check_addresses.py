#!/usr/bin/env python3
"""Checks every address of the game's address tables against an SFTK.exe.

usage: python -I tools/check_addresses.py <exe> <steam|community>

The tables are the address tables of TABLES (src/game/BattleAddresses.inc and PortAddresses.inc, the files the C++
tables are built from),
read by tools/address_table.py, plus src/game/MementoTable.inc or MementoTable.Community.inc. Each row says what to
verify:

  CODE    the function (or the patch site in one) sits in an executable section and starts with the row's signature
          (?? = a byte that differs between the builds or is relocated)
  SITE    a guest feature's site (src/sfxt/GuestSites.inc): as CODE, its original bytes
  TEXT    a string the code reads: in read-only data, the row's text and its NUL
  VTABLE  the vftable sits in read-only initialized data, its RTTI type descriptor (through the complete object
          locator at vftable - 4) has the row's name, and its first two slots point into code
  DATA    the global lies in a writable section
  OFFSET  a field offset inside an engine object: no exe can show it, so it is only counted (layout)
  memento the same as VTABLE, the RTTI name made from the table's class comment
  RING    the class of VTABLE row group.field records into a GameMementoKey at the row's key offset: its slot 6 (or the
          function a one-jump thunk there goes to) is the record template, `cmp dword ptr [ebx+key], 0` and
          `lea edi, [ebx+key]` at +0x32 and a call of mementoKey.initialize in it. And every call of Initialize in the
          exe is one of these records or mementoKey.inputRecord: no class records into a ring the table does not list.
  SEED    the class of VTABLE row group.field embeds an EmRandom at the row's offset: the row's constructor (up to its
          first `ret` before int3 padding) stores the class's vftable at [reg] and rng.emRandom's at [reg + offset].

A row whose VA for the build is 0 is absent there and only counted. The exe must be unpacked (a packed exe's code is
encrypted: the signatures fail). Exit code 0 when every present row passes, 1 otherwise. Standard library only.
"""
import re
import struct
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import address_table  # noqa: E402

EXEC, WRITE, DISCARD = 0x20000000, 0x80000000, 0x02000000
LINK_TIMES = {"steam": 0x515E967B, "community": 0x515E88D7}  # one per address_table.BUILDS
SLOTS_IN_CODE = 2
SRC_GAME = Path(__file__).resolve().parent.parent / "src" / "game"
# The address tables checked, each in address_table.py's row form; their RING and SEED rows name VTABLE rows (and
# rng.emRandom) of the same table.
TABLES = [SRC_GAME / "BattleAddresses.inc", SRC_GAME / "PortAddresses.inc", SRC_GAME.parent / "sfxt" / "GuestSites.inc"]
# The row argument a row is checked by: a CODE row's signature and a SITE row's original bytes (both code bytes at the VA),
# a VTABLE row's RTTI name, a TEXT row's string.
VERIFIED_BY = {"CODE": "signature", "SITE": "orig", "VTABLE": "rtti", "TEXT": "text"}
MEMENTO_TABLES = {"steam": "MementoTable.inc", "community": "MementoTable.Community.inc"}
MEMENTO = re.compile(r'^\s*\{(0x[0-9A-Fa-f]+), 0x[0-9A-Fa-f]+\},\s*// (.+)$')
RECORD_SLOT, RECORD_KEY_AT, RECORD_SPAN = 6, 0x32, 0x160
THUNK = bytes.fromhex("55 8B EC 5D E9")  # push ebp; mov ebp, esp; pop ebp; jmp rel32
CTOR_SPAN = 0x1000  # the longest constructor a SEED row may name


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


def check_text(image, va, text):
    section = image.section(va)
    if section is None or section[5] & (EXEC | WRITE):
        return "not in read-only data"
    wanted = text.encode("latin1") + b"\0"
    found = image.read(va, len(wanted))
    return None if found == wanted else f"holds {found!r}, wanted {wanted!r}"


def check_data(image, va):
    section = image.section(va)
    return None if section is not None and section[5] & WRITE else "not in a writable section"


def rel32_target(image, at):
    """The target of the call or jmp rel32 whose opcode is at `at`."""
    return at + 5 + struct.unpack("<i", image.read(at + 1, 4))[0]


def record_of(image, vftable):
    """A class's record: its vftable's slot 6, or where a one-jump thunk there goes."""
    slot = image.dword(vftable + 4 * RECORD_SLOT)
    if slot is None or not image.in_code(slot):
        return None
    return rel32_target(image, slot + 4) if image.read(slot, 5) == THUNK else slot


def record_key(body):
    """The key offset the record template compares and takes (disp32 or disp8 form), or None."""
    at = RECORD_KEY_AT
    if body[at:at + 2] == bytes([0x83, 0xBB]) and body[at + 6] == 0 and body[at + 7:at + 9] == bytes([0x8D, 0xBB]):
        key = struct.unpack_from("<I", body, at + 2)[0]
        return key if struct.unpack_from("<I", body, at + 9)[0] == key else None
    if body[at:at + 2] == bytes([0x83, 0x7B]) and body[at + 3] == 0 and body[at + 4:at + 6] == bytes([0x8D, 0x7B]):
        return body[at + 2] if body[at + 6] == body[at + 2] else None
    return None


def calls_to(image, target):
    """Every `call rel32` to target in the exe's executable sections."""
    sites = []
    for _, rva, _, raw, rsize, flags in image.sections:
        if not flags & EXEC:
            continue
        code = image.data[raw:raw + rsize]
        for m in re.finditer(re.escape(bytes([0xE8])), code):
            i = m.start()
            if i + 5 <= len(code) and image.base + rva + i + 5 + struct.unpack_from("<i", code, i + 1)[0] == target:
                sites.append(image.base + rva + i)
    return sites


def check_ring(image, vftable, key):
    record = record_of(image, vftable)
    if record is None:
        return None, "slot 6 does not point into code"
    body = image.read(record, RECORD_SPAN)
    found = record_key(body) if body else None
    if found != key:
        return record, f"record {record:#x} is not the template with key {key:#x} (found {found and hex(found)})"
    return record, None


def check_ring_callers(image, initialize, records):
    """Every call of Initialize lies in one of `records` (each one RECORD_SPAN long) and each record calls it."""
    sites = calls_to(image, initialize)
    stray = [s for s in sites if not any(r <= s < r + RECORD_SPAN for r in records)]
    silent = [r for r in records if not any(r <= s < r + RECORD_SPAN for s in sites)]
    problems = [f"a call of Initialize at {s:#x} is in no listed record" for s in stray]
    problems += [f"record {r:#x} calls no Initialize" for r in silent]
    return len(sites), problems


def function_body(image, va):
    """The bytes from va up to its first ret (C3, or C2 imm16) followed by int3 padding, or None."""
    body = image.read(va, CTOR_SPAN)
    if body is None:
        return None
    m = re.search(rb"\xC3\xCC|\xC2..\xCC", body, re.S)
    return body[:m.end() - 1] if m else None


def stores_immediate(body, disp, value):
    """Whether body has `mov dword ptr [reg + disp], value` (disp 0: [reg]; no SIB, no absolute address)."""
    imm = struct.pack("<I", value)
    if disp == 0:
        forms = [bytes([0xC7, r]) + imm for r in range(8) if r not in (4, 5)]
    elif disp < 0x80:
        forms = [bytes([0xC7, 0x40 | r, disp]) + imm for r in range(8) if r != 4]
    else:
        forms = [bytes([0xC7, 0x80 | r]) + struct.pack("<I", disp) + imm for r in range(8) if r != 4]
    return any(form in body for form in forms)


def check_seed(image, ctor, vftable, emrandom, offset):
    if not image.in_code(ctor):
        return "the constructor is not in an executable section"
    body = function_body(image, ctor)
    if body is None:
        return "the constructor has no ret before int3 padding within %#x bytes" % CTOR_SPAN
    if not stores_immediate(body, 0, vftable):
        return f"the constructor {ctor:#x} does not store the class's vftable {vftable:#x} at [reg]"
    if not stores_immediate(body, offset, emrandom):
        return f"the constructor {ctor:#x} does not store the EmRandom vftable {emrandom:#x} at [reg + {offset:#x}]"
    return None


def class_to_rtti(cpp_name):
    return ".?AV" + "@".join(reversed(cpp_name.split("::"))) + "@@"


def address_rows(table, build):
    """(label, kind, va, verify) for each row of one address table (address_table.py), in the file's order."""
    rows = []
    for row in table.rows:
        if row.kind == "RING":
            vftable = table.get("VTABLE", row.group, row.field).value(build)
            rows.append((f"ring {row.label}", "RING", vftable, row.args["key"]))
        elif row.kind == "SEED":
            vftable = table.get("VTABLE", row.group, row.field).value(build)
            emrandom = table.get("VTABLE", "rng", "emRandom").value(build)
            rows.append((f"seed {row.label}", "SEED", row.value(build), (vftable, emrandom, row.args["offset"])))
        else:
            verify = row.args[VERIFIED_BY[row.kind]] if row.kind in VERIFIED_BY else None
            rows.append((row.label, row.kind, row.value(build), verify))
    return rows


def table_rows(build):
    """(label, kind, va, verify) for each row of the address tables (TABLES) and the build's memento table."""
    rows = [r for path in TABLES for r in address_rows(address_table.read(path), build)]
    for line in (SRC_GAME / MEMENTO_TABLES[build]).read_text().splitlines():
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
    failures, checked, absent, layout = [], 0, 0, 0
    records = set()
    if image.link_time != LINK_TIMES[build]:
        failures.append(("exe", f"link time is {image.link_time:#x}, the {build} build is {LINK_TIMES[build]:#x}"))
    rows = table_rows(build)
    for label, kind, va, verify in rows:
        if va == 0:
            absent += 1
            continue
        if kind == "OFFSET":
            layout += 1
            continue
        checked += 1
        if kind in ("CODE", "SITE"):
            problem = check_code(image, va, verify)
        elif kind == "TEXT":
            problem = check_text(image, va, verify)
        elif kind == "DATA":
            problem = check_data(image, va)
        elif kind == "RING":
            record, problem = check_ring(image, va, verify)
            records.add(record)
        elif kind == "SEED":
            problem = check_seed(image, va, *verify)
        elif verify is None:  # the template row: only that it is a vftable at all
            problem = check_vtable(image, va, image.rtti_name(va)) if image.rtti_name(va) else "no RTTI"
        else:
            problem = check_vtable(image, va, verify)
        if problem:
            failures.append((f"{label} {va:#x}", problem))
    code = {label: va for label, kind, va, _ in rows if kind == "CODE"}
    if records:
        records.add(code["mementoKey.inputRecord"])
        sites, problems = check_ring_callers(image, code["mementoKey.initialize"], records - {None})
        checked += 1
        failures += [("Initialize callers", p) for p in problems]
        print(f"{build}: {sites} calls of GameMementoKey::Initialize, in {len(records - {None})} records")
    for what, problem in failures:
        print(f"FAIL {what}: {problem}")
    print(f"{build}: checked {checked}, passed {checked - len([f for f in failures if f[0] != 'exe'])}, "
          f"failed {len(failures)}, absent {absent}, layout offsets (unchecked) {layout}")
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
