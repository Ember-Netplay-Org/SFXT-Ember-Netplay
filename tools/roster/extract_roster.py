#!/usr/bin/env python3
"""Reads the game's const.lua and writes SFxT's pick space.

    python -I tools/roster/extract_roster.py <game folder> [--check]

<game folder> is the folder that holds patch/CMN/boot/game/const.lua. The tool
writes data/pick-space.json (the exported pick space, for the room host and
tools) and src/ember/SfxtRosterData.inc (the same data as C++ tables for
SfxtRoster.cxx). Both carry the sha256 of the const.lua they came from, which is
the data fingerprint: two copies with the same const.lua have the same pick
space. --check writes nothing and fails when the files on disk differ from what
the game folder would produce.

Only the Lua that const.lua uses is read: `name = { ... }` tables whose entries
are `['key'] = value`, `key = value` or bare values, with quoted strings,
numbers, true/false/nil and nested tables. Anything else (arithmetic, calls,
a second assignment form) stops the tool with the line it could not read.
Display names are this file's own table, keyed by the game's three-letter code;
no game text is copied.
"""
import hashlib
import json
import re
import sys
from pathlib import Path

CONST_LUA = Path("patch/CMN/boot/game/const.lua")
REPO = Path(__file__).resolve().parent.parent.parent
JSON_OUT = REPO / "data" / "pick-space.json"
INC_OUT = REPO / "src" / "ember" / "SfxtRosterData.inc"

# The colour choices a pick offers, as the game's own select offers them: 0 the
# costume's own colours (colour file 1), 1 its second colours (file 2), 2 to 4 the
# player's custom slots 1 to 3 (file 1 painted with the slot's ten palette ids,
# which travel in the seat's payload). The game loads <CODE>_<costume>_<file>.obj.emm
# for the request's colour file; check_colour_files checks the data has files 1
# and 2 for every costume. Not read from const.lua; docs/design/EMBER_COSTUMES.md
# has the evidence.
COLOUR_COUNT = 5
# The game's names of costumes 1 to 3 (ID_CHM_0200, 0204, 0203 in the exe's
# costume name table): a fighter with costume_num 1 has the first alone.
COSTUME_NAMES = ["Original", "Swap", "Alternate"]
COLOUR_FILES = (1, 2)

# The fighters the PC exe hides and the Complete PC Fix's data carries
# (src/sfxt/Guests.hxx): their picks have one costume.
GUESTS = {"MGM", "PCM", "WHC", "BLC", "CMG"}

NAMES = {
    "RYU": "Ryu", "KEN": "Ken", "CNL": "Chun-Li", "CMY": "Cammy", "GUL": "Guile",
    "ABL": "Abel", "DSM": "Dhalsim", "SGT": "Sagat", "RLN": "Rolento", "IBK": "Ibuki",
    "PSN": "Poison", "HUG": "Hugo", "RFS": "Rufus", "ZGF": "Zangief", "VEG": "M. Bison",
    "JRI": "Juri", "GKI": "Akuma", "SKR": "Sakura", "BLK": "Blanka", "BLR": "Vega",
    "BSN": "Balrog", "GUY": "Guy", "CDY": "Cody", "ELN": "Elena", "DDL": "Dudley",
    "KAZ": "Kazuya", "NIN": "Nina", "ASK": "Asuka", "LIL": "Lili", "HEI": "Heihachi",
    "KUM": "Kuma", "PAU": "Paul", "LAW": "Law", "KIN": "King", "MAR": "Marduk",
    "HWO": "Hwoarang", "STE": "Steve", "BOB": "Bob", "JUL": "Julia", "JIN": "Jin",
    "XIA": "Xiaoyu", "OGR": "Ogre", "LRS": "Lars", "ALS": "Alisa", "YOS": "Yoshimitsu",
    "RAV": "Raven", "JAC": "Jack-X", "BRY": "Bryan", "CHR": "Christie", "LEI": "Lei",
    "MGM": "Mega Man", "PCM": "Pac-Man", "WHC": "Toro", "BLC": "Kuro", "CMG": "Cole",
}
STAGE_NAMES = {
    "TRN": "Training Stage", "UWZ": "Urban War Zone", "JUR": "Jurassic Era Research Facility",
    "ELV": "Cosmic Elevator", "DET": "The Pitstop 109", "HFP": "The Half Pipe",
    "BFU": "Blast Furnace", "MAD": "Mad Gear Hideout", "MSR": "Mishima Estate",
    "ANT": "Antarctica", "PDB": "Pandora's Box",
}
# The game's stage types and the C++ enumerators they become.
STAGE_KINDS = {"TRAINING": "Training", "NORMAL": "Normal", "MBOSS": "MidBoss", "LBOSS": "FinalBoss"}


class LuaError(Exception):
    pass


# ---------------------------------------------------------------- Lua reader

TOKEN = re.compile(
    r"""(?P<space>[ \t\r\n]+)
    |(?P<comment>--(?:\[(?P<eq>=*)\[.*?\](?P=eq)\]|[^\n]*))
    |(?P<str>'(?:[^'\\\n]|\\.)*'|"(?:[^"\\\n]|\\.)*")
    |(?P<num>[0-9]+(?:\.[0-9]*)?(?:[eE][-+]?[0-9]+)?|\.[0-9]+)
    |(?P<name>[A-Za-z_][A-Za-z_0-9]*)
    |(?P<sym>[{}\[\]=,;-])""",
    re.X | re.S,
)
ESCAPE = re.compile(r"\\(.)", re.S)


def tokenize(text):
    """Yields (kind, value, line) without spaces and comments, lazily: text
    after the last table read is never looked at."""
    pos, line = 0, 1
    while pos < len(text):
        m = TOKEN.match(text, pos)
        if not m:
            raise LuaError(f"line {line}: cannot read {text[pos:pos + 20]!r}")
        chunk = m.group(0)
        if m.group("str") is not None:
            yield ("str", ESCAPE.sub(r"\1", chunk[1:-1]), line)
        elif m.group("num") is not None:
            yield ("num", float(chunk) if re.search(r"[.eE]", chunk) else int(chunk), line)
        elif m.group("name") is not None:
            yield ("name", chunk, line)
        elif m.group("sym") is not None:
            yield ("sym", chunk, line)
        line += chunk.count("\n")
        pos = m.end()


class Reader:
    """Reads one value at a time from a token list."""

    def __init__(self, tokens):
        self.tokens, self.at = tokens, 0

    def peek(self):
        return self.tokens[self.at] if self.at < len(self.tokens) else ("end", None, 0)

    def take(self, kind=None, value=None):
        tok = self.peek()
        if tok[0] == "end" or (kind and tok[0] != kind) or (value is not None and tok[1] != value):
            want = value if value is not None else kind
            raise LuaError(f"line {tok[2]}: expected {want}, found {tok[1]!r}")
        self.at += 1
        return tok

    def is_sym(self, value):
        tok = self.peek()
        return tok[0] == "sym" and tok[1] == value

    def value(self):
        kind, val, line = self.peek()
        if kind in ("str", "num"):
            self.at += 1
            return val
        if kind == "sym" and val == "-":
            self.at += 1
            return -self.take("num")[1]
        if kind == "name" and val in ("true", "false", "nil"):
            self.at += 1
            return {"true": True, "false": False, "nil": None}[val]
        if kind == "sym" and val == "{":
            return self.table()
        raise LuaError(f"line {line}: cannot read a value at {val!r}")

    def key(self):
        """A table entry's key, or None when the entry is a bare value."""
        kind, val, _ = self.peek()
        nxt = self.tokens[self.at + 1] if self.at + 1 < len(self.tokens) else None
        if kind == "sym" and val == "[":
            self.at += 1
            key = self.value()
            self.take("sym", "]")
            self.take("sym", "=")
            return key
        if kind == "name" and nxt and nxt[:2] == ("sym", "="):
            self.at += 2
            return val
        return None

    def table(self):
        """A table as a dict when every entry has a key, a list when none has."""
        self.take("sym", "{")
        keyed, bare = {}, []
        while not self.is_sym("}"):
            key = self.key()
            val = self.value()
            if key is None:
                bare.append(val)
            elif key in keyed:
                raise LuaError(f"line {self.peek()[2]}: key {key!r} given twice")
            else:
                keyed[key] = val
            if self.is_sym(",") or self.is_sym(";"):
                self.at += 1
            elif not self.is_sym("}"):
                tok = self.peek()
                raise LuaError(f"line {tok[2]}: expected , or }}, found {tok[1]!r}")
        self.take("sym", "}")
        if keyed and bare:
            raise LuaError("a table mixes keyed and bare entries")
        return keyed if keyed else bare


def global_table(text, name):
    """The value of the top-level `name = { ... }` assignment in `text`."""
    tokens = tokenize(text)
    recent = []
    for tok in tokens:
        recent = (recent + [tok])[-3:]
        if [t[:2] for t in recent] == [("name", name), ("sym", "="), ("sym", "{")]:
            break
    else:
        raise LuaError(f"no `{name} = {{` table")
    body, depth = [recent[2]], 1
    for tok in tokens:
        body.append(tok)
        depth += (tok[:2] == ("sym", "{")) - (tok[:2] == ("sym", "}"))
        if depth == 0:
            return Reader(body).table()
    raise LuaError(f"`{name}` is not closed")


# ------------------------------------------------------------- pick space

def need(entry, key, kind, where):
    if not isinstance(entry, dict) or key not in entry or not isinstance(entry[key], kind) or isinstance(entry[key], bool):
        raise LuaError(f"{where}: missing or wrong {key}")
    return entry[key]


def fighters_of(table):
    if not isinstance(table, list) or not table:
        raise LuaError("charas is not a list of fighters")
    fighters, seen = [], set()
    for index, entry in enumerate(table):
        where = f"charas[{index}]"
        code = need(entry, "code", str, where)
        costumes = need(entry, "costume_num", int, where)
        if not re.fullmatch(r"[A-Z0-9]{3}", code) or code in seen:
            raise LuaError(f"{where}: bad or repeated code {code!r}")
        if code not in NAMES:
            raise LuaError(f"{where}: no English name for {code} in NAMES")
        if not 1 <= costumes <= 3:
            raise LuaError(f"{where}: {code} has {costumes} costumes")
        seen.add(code)
        fighters.append({"id": index, "code": code, "name": NAMES[code], "costumes": costumes, "guest": code in GUESTS})
    if seen != set(NAMES):
        raise LuaError(f"names for fighters the game lacks: {sorted(set(NAMES) - seen)}")
    return fighters


def stages_of(table):
    if not isinstance(table, list) or not table:
        raise LuaError("fields is not a list of stages")
    stages, seen = [], set()
    for index, entry in enumerate(table):
        where = f"fields[{index}]"
        code = need(entry, "code", str, where)
        floors = need(entry, "floor_count", int, where)
        kind = need(entry, "type", str, where)
        if code in seen or code not in STAGE_NAMES or kind not in STAGE_KINDS or not 1 <= floors <= 3:
            raise LuaError(f"{where}: unusable stage {code!r} kind {kind!r} floors {floors}")
        seen.add(code)
        stages.append({"id": index, "code": code, "name": STAGE_NAMES[code], "floors": floors,
                       "kind": kind, "versus": kind != "TRAINING"})
    if seen != set(STAGE_NAMES):
        raise LuaError(f"names for stages the game lacks: {sorted(set(STAGE_NAMES) - seen)}")
    return stages


def pick_space(lua_bytes):
    text = lua_bytes.decode("utf-8", errors="replace")
    digest = hashlib.sha256(lua_bytes).hexdigest()
    return {
        "game": "sfxt",
        "source": {"file": CONST_LUA.as_posix(), "sha256": digest},
        "fingerprint": f"sfxt-picks/{digest[:16]}",
        "colours": COLOUR_COUNT,
        "costumeNames": COSTUME_NAMES,
        "fighters": fighters_of(global_table(text, "charas")),
        "stages": stages_of(global_table(text, "fields")),
    }


def check_colour_files(game_folder, fighters):
    """Every costume of every fighter has the colour files a pick can name."""
    chara = Path(game_folder) / "resource/CMN/battle/chara"
    for f in fighters:
        for costume in range(1, f["costumes"] + 1):
            for colour in COLOUR_FILES:
                name = f"{f['code']}_{costume:02d}_{colour:02d}.obj.emm"
                if not (chara / f["code"] / name).is_file():
                    raise LuaError(f"{chara / f['code'] / name} is missing: colour {colour} of {f['code']} costume {costume}")


def to_json(space):
    return json.dumps(space, indent=1, sort_keys=True, ensure_ascii=True) + "\n"


def c_string(text):
    return '"' + text.replace("\\", "\\\\").replace('"', '\\"') + '"'


def to_inc(space):
    lines = [
        "// Generated by tools/roster/extract_roster.py from the game's const.lua. Do not edit.",
        "// Included by SfxtRoster.cxx inside namespace sfxte::roster.",
        f"constexpr const char kFingerprint[] = {c_string(space['fingerprint'])};",
        f"constexpr const char kSourceSha256[] = {c_string(space['source']['sha256'])};",
        f"constexpr int kDataColours = {space['colours']};",
        "constexpr const char* kCostumeNames[] = {" + ", ".join(c_string(n) for n in space["costumeNames"]) + "};",
        "",
        "constexpr Fighter kFighters[] = {",
    ]
    for f in space["fighters"]:
        lines.append(f"\t{{{c_string(f['code'])}, {c_string(f['name'])}, {f['costumes']}, {str(f['guest']).lower()}}},")
    lines += ["};", "", "constexpr Stage kStages[] = {"]
    for s in space["stages"]:
        kind = STAGE_KINDS[s["kind"]]
        lines.append(f"\t{{{c_string(s['code'])}, {c_string(s['name'])}, {s['floors']}, StageKind::{kind}, {str(s['versus']).lower()}}},")
    lines += ["};", ""]
    return "\n".join(lines)


def write_or_check(path, text, check):
    if check:
        if not path.exists() or path.read_bytes() != text.encode("utf-8"):
            raise LuaError(f"{path} differs from the game's data; regenerate it")
        return
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_bytes(text.encode("utf-8"))


def main(argv):
    args = [a for a in argv if a != "--check"]
    if len(args) != 1:
        raise SystemExit(__doc__)
    path = Path(args[0]) / CONST_LUA
    if not path.is_file():
        raise SystemExit(f"{path} not found")
    try:
        space = pick_space(path.read_bytes())
        check_colour_files(args[0], space["fighters"])
        check = "--check" in argv
        write_or_check(JSON_OUT, to_json(space), check)
        write_or_check(INC_OUT, to_inc(space), check)
    except LuaError as error:
        raise SystemExit(f"extract_roster: {path}: {error}")
    print(f"{len(space['fighters'])} fighters, {len(space['stages'])} stages, {space['fingerprint']}")


if __name__ == "__main__":
    main(sys.argv[1:])
