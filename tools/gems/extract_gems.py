#!/usr/bin/env python3
"""Reads the game exe's gem tables and writes them as data and C++ tables.

    python -I tools/gems/extract_gems.py <game folder> [--check]
    python -I tools/gems/extract_gems.py --check

<game folder> is the folder that holds SFTK.exe: the community "Complete PC
Fix" executable. The tool reads three tables from the exe's PE image, by
virtual address: the 265-gem parameter table, the 265-gem text table (name and
effect keys), and the 53 per-fighter sample unit pairs. It writes
data/gems.json (the exported tables, for tools and the room host) and
src/ember/SfxtGemData.inc (the same data as C++ tables). Both carry the sha256
of the exe they came from, which is the data fingerprint: the table addresses
belong to this one build, so any other exe stops the tool. --check writes
nothing and fails when the files on disk differ from what the exe would
produce. --check without a game folder needs no exe: it fails when
data/gems.json is not in the tool's own format, or SfxtGemData.inc is not what
that file renders to.
"""
import argparse
import hashlib
import json
import struct
import sys
from pathlib import Path
from typing import NamedTuple

REPO = Path(__file__).resolve().parent.parent.parent
JSON_OUT = REPO / "data" / "gems.json"
INC_OUT = REPO / "src" / "ember" / "SfxtGemData.inc"

EXE_NAME = "SFTK.exe"
# The community Complete PC Fix exe the addresses below belong to.
EXE_SHA256 = "13d700930fc09cea337be979dcbf43d65653cb6750eb393d00c05a855b53e560"

MAX_KEY_BYTES = 64
EMPTY_SLOT = 0xFFFF
EFFECTS_PER_GEM = 3


class Layout(NamedTuple):
    """Where the tables sit in an exe image, and how many rows each holds."""
    param_va: int
    text_va: int
    sample_va: int
    gem_count: int
    sample_count: int


GAME_LAYOUT = Layout(param_va=0xF35500, text_va=0xF69190, sample_va=0xF68E40, gem_count=265, sample_count=53)


class GemError(Exception):
    pass


# ------------------------------------------------------------------- PE image

class Image:
    """Maps a virtual address in a PE image to bytes through its sections.

    A VA falls in the section whose [VirtualAddress + ImageBase,
    +max(VirtualSize, SizeOfRawData)) holds it.
    """

    def __init__(self, data):
        self.data = data
        if data[:2] != b"MZ":
            raise GemError("not a PE exe: no MZ header")
        pe = struct.unpack_from("<I", data, 0x3C)[0]
        if data[pe:pe + 4] != b"PE\0\0":
            raise GemError("no PE signature at the e_lfanew offset")
        sections = struct.unpack_from("<H", data, pe + 6)[0]
        opt_size = struct.unpack_from("<H", data, pe + 20)[0]
        self.image_base = struct.unpack_from("<I", data, pe + 24 + 28)[0]
        self.sections = []
        for i in range(sections):
            off = pe + 24 + opt_size + 40 * i
            vsize, va, rsize, raw = struct.unpack_from("<IIII", data, off + 8)
            self.sections.append((va + self.image_base, max(vsize, rsize), raw))

    def at(self, va, count):
        """count bytes at virtual address va, or fail."""
        for sva, span, raw in self.sections:
            if sva <= va < sva + span:
                start = raw + (va - sva)
                chunk = self.data[start:start + count]
                if len(chunk) != count:
                    raise GemError(f"VA 0x{va:x} runs past the end of its section")
                return chunk
        raise GemError(f"VA 0x{va:x} is not in any section")

    def string(self, va):
        """The NUL-terminated ASCII string at va; pointer 0 means none.

        A single space is the game's marker for no key.
        """
        if va == 0:
            return ""
        raw = self.at(va, MAX_KEY_BYTES)
        end = raw.find(b"\0")
        if end < 0:
            raise GemError(f"string at VA 0x{va:x} is not NUL-terminated")
        text = raw[:end].decode("ascii", errors="replace")
        return "" if text == " " else text


# -------------------------------------------------------------- small readers

def u16s(raw):
    return struct.unpack("<" + "H" * (len(raw) // 2), raw)


def u32s(raw):
    return struct.unpack("<" + "I" * (len(raw) // 4), raw)


def signed(value, bits):
    """value, read as an unsigned integer of `bits` bits, as a two's complement number."""
    return value - (1 << bits) if value >= 1 << (bits - 1) else value


# ---------------------------------------------------------------- gem records

def parse_param(image, layout, index):
    """One 36-byte parameter record: 18 u16 words w0..w17.

    w0 id, w1 kind (1 boost, 0 assist), w2 category, w3 slot cost, w4..w5
    duration in frames, w6..w11 three (effect type, magnitude) pairs (type -1:
    no effect in that slot), w12 condition kind, w13 its variant (which moves
    count), w14 its count, w15..w16 penalty kind and amount, w17 unused.
    """
    w = u16s(image.at(layout.param_va + 36 * index, 36))
    if w[17] != 0:
        raise GemError(f"gem {index}: an unused word is not zero")
    kind = {1: "boost", 0: "assist"}.get(w[1])
    if kind is None:
        raise GemError(f"gem {index}: unknown kind {w[1]}")
    if not 1 <= w[3] <= 3:
        raise GemError(f"gem {index}: slot cost {w[3]} out of range")
    return {
        "id": w[0], "kind": kind, "category": w[2], "slots": w[3],
        "durationFrames": w[4] | (w[5] << 16),
        "effects": [{"type": signed(w[6 + 2 * slot], 16), "magnitude": signed(w[7 + 2 * slot], 16)}
                    for slot in range(EFFECTS_PER_GEM)],
        "condition": {"kind": signed(w[12], 16), "variant": w[13], "count": w[14]},
        "penalty": {"kind": signed(w[15], 16), "amount": signed(w[16], 16)},
    }


def parse_text(image, layout, index):
    """One 56-byte text record: 14 u32 fields f0..f13."""
    f = u32s(image.at(layout.text_va + 56 * index, 56))
    return {
        "id": f[0] & 0xFFFF,
        "nameKey": image.string(f[1]),
        "flag": f[2],
        "level": signed(f[3], 32),
        "effectKeys": [(image.string(f[4 + 2 * slot]), f[5 + 2 * slot]) for slot in range(EFFECTS_PER_GEM)],
        "conditionKey": image.string(f[10]),
        "penaltyKey": image.string(f[11]),
        "penaltyDisplay": f[12],
        "number": f[13] & 0xFFFF,
    }


def merge_gems(image, layout):
    """The parameter and text tables joined on table order; ids must agree.

    An effect slot keeps its own text key, so a gem whose second slot is empty
    and third is not still reads the third slot's key; the empty slots are then
    dropped.
    """
    gems = []
    for index in range(layout.gem_count):
        param = parse_param(image, layout, index)
        text = parse_text(image, layout, index)
        if text["id"] != param["id"]:
            raise GemError(
                f"gem {index}: parameter id {param['id']} does not match text id {text['id']}")
        effects = [{**effect, "textKey": key, "display": display}
                   for effect, (key, display) in zip(param["effects"], text["effectKeys"])
                   if effect["type"] != -1]
        gems.append({
            **param,
            "effects": effects,
            "condition": {**param["condition"], "textKey": text["conditionKey"]},
            "penalty": {**param["penalty"], "textKey": text["penaltyKey"],
                        "display": text["penaltyDisplay"]},
            "nameKey": text["nameKey"],
            "flag": text["flag"],
            "level": text["level"],
            "number": text["number"],
        })
    return gems


def parse_samples(image, layout):
    """53 sample rows: char code[4], unit A at +4, unit B at +10 (3 u16 ids)."""
    samples = {}
    for index in range(layout.sample_count):
        raw = image.at(layout.sample_va + 16 * index, 16)
        code = raw[:3].decode("ascii", errors="replace")
        if raw[3] != 0 or not code.isalpha():
            raise GemError(f"sample {index}: bad character code {raw[:4]!r}")
        if code in samples:
            raise GemError(f"sample {index}: repeated character code {code!r}")
        units = []
        for offset in (4, 10):
            ids = [gem for gem in u16s(raw[offset:offset + 6]) if gem != EMPTY_SLOT]
            if not ids:
                raise GemError(f"sample {index}: {code} has an empty unit")
            units.append(ids)
        samples[code] = units
    return samples


def gem_data(exe_bytes):
    digest = hashlib.sha256(exe_bytes).hexdigest()
    if digest != EXE_SHA256:
        raise GemError(
            f"{EXE_NAME} sha256 is {digest}, not {EXE_SHA256}: the gem table "
            "addresses belong to the community Complete PC Fix exe only")
    return read_tables(Image(exe_bytes), GAME_LAYOUT, digest)


def read_tables(image, layout, digest):
    return {
        "source": EXE_NAME,
        "sha256": digest,
        "gems": merge_gems(image, layout),
        "samples": parse_samples(image, layout),
    }


# ------------------------------------------------------------------ rendering

def to_json(data):
    return json.dumps(data, indent=2, ensure_ascii=True) + "\n"


def c_string(text):
    return '"' + text.replace("\\", "\\\\").replace('"', '\\"') + '"'


def render_record(gem):
    kind = "Boost" if gem["kind"] == "boost" else "Assist"
    effects = ", ".join(
        "{%d, %d, %s, %d}" % (
            e.get("type", -1), e.get("magnitude", 0), c_string(e.get("textKey", "")),
            e.get("display", 0))
        for e in (gem["effects"] + [{}] * 3)[:3])
    cond, pen = gem["condition"], gem["penalty"]
    return ("\t{%d, GemKind::%s, %d, %d, %d, {{%s}}, {%d, %d, %s}, {%d, %d, %s, %d}, %s, %d, %d, %d},"
            % (gem["id"], kind, gem["category"], gem["slots"], gem["durationFrames"], effects,
               cond["kind"], cond["count"], c_string(cond["textKey"]),
               pen["kind"], pen["amount"], c_string(pen["textKey"]), pen["display"],
               c_string(gem["nameKey"]), gem["flag"], gem["level"], gem["number"]))


def to_inc(data):
    lines = [
        f"// Written by tools/gems/extract_gems.py from {EXE_NAME} sha256 "
        f"{data['sha256']}. Do not edit.",
        f"constexpr const char kGemDataSha256[] = {c_string(data['sha256'])};",
        "",
        "constexpr GemRecord kGemRecords[] = {",
    ]
    lines += [render_record(gem) for gem in data["gems"]]
    lines += ["};", "", "constexpr SampleUnits kSampleUnits[] = {"]
    for code, units in data["samples"].items():
        # std::array<std::array<u16, 3>, 2>: each level's braces doubled, so no brace elision applies.
        rendered = []
        for ids in units:
            ids = ids + [EMPTY_SLOT] * (3 - len(ids))
            rendered.append("{{" + ", ".join("kNoGem" if i == EMPTY_SLOT else str(i) for i in ids) + "}}")
        lines.append('\t{"%s", {{%s}}},' % (code, ", ".join(rendered)))
    lines += ["};", ""]
    return "\n".join(lines)


def write_or_check(path, text, check):
    if check:
        if not path.exists() or path.read_bytes() != text.encode("utf-8"):
            raise GemError(f"{path} differs from the game's data; regenerate it")
        return
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_bytes(text.encode("utf-8"))


def load_data(game_folder, check, parser):
    """The tables: from the exe in game_folder, or (--check alone) from data/gems.json."""
    if game_folder is not None:
        path = game_folder / EXE_NAME
        if not path.is_file():
            raise GemError(f"{path} not found")
        return gem_data(path.read_bytes())
    if not check:
        parser.error("a game folder is required, except with --check")
    try:
        return json.loads(JSON_OUT.read_text(encoding="utf-8"))
    except (OSError, ValueError) as error:
        raise GemError(f"{JSON_OUT} cannot be read: {error}")


def main(argv):
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("game_folder", nargs="?", type=Path, help=f"the folder that holds {EXE_NAME}")
    parser.add_argument("--check", action="store_true", help="write nothing; fail when the files differ")
    args = parser.parse_args(argv)
    try:
        data = load_data(args.game_folder, args.check, parser)
        write_or_check(JSON_OUT, to_json(data), args.check)
        write_or_check(INC_OUT, to_inc(data), args.check)
    except GemError as error:
        raise SystemExit(f"extract_gems: {error}")
    kinds = {}
    for gem in data["gems"]:
        kinds[gem["kind"]] = kinds.get(gem["kind"], 0) + 1
    print(f"{len(data['gems'])} gems ({kinds.get('boost', 0)} boost, "
          f"{kinds.get('assist', 0)} assist), {len(data['samples'])} sample rows, "
          f"{data['sha256']}")


if __name__ == "__main__":
    main(sys.argv[1:])
