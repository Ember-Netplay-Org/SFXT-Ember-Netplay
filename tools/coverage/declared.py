"""What the code says it saves and hashes, read from the source: the gap list (BattleExtras, E1-E9), FlowState, the
hash masks (HashMasks.cxx), the memento ring keys and the globals other modules own (BattleAddresses.inc). Python
stdlib only; every number comes from the C++ files, so the checker notices when the code changes and the table does
not. snapshot() is the one form both the table and the checker use.

Owners are named the way state_coverage.json names them: a class's full RTTI name, or a pointee path such as
"XG::SFTK::Battle::Detail::System->+0x54" (the object a pointer field of that class points at).
"""
import ast
import dataclasses
import fnmatch
import os
import re
import sys

sys.path.insert(0, os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
import address_table  # noqa: E402

PREFIX = "XG::SFTK::Battle::"
SYSTEM = PREFIX + "Detail::System"
CHARA = PREFIX + "Chara::Detail::Actor"
CHARA_ACTION = PREFIX + "Chara::Detail::ActionComponent"
PROJECTILE = PREFIX + "Projectile::Detail::Actor"
INPUT_DETAIL = PREFIX + "Input::Detail::Director"
MATCH = PREFIX + "Match::Director"
TIME_STATE = "time state (DirectorMediator slot 13)"
TEAM_RECORD = "time state team record (+0x74 vector, 0x304 each)"
VOICE = "fighter voice component (C 0x4FC680)"
VFX_VISUAL = PREFIX + "Vfx::Impl::SettingComponent"  # every Vfx object's visual has its layout (S 0x874DB0)
NUMBER = r"(0x[0-9A-Fa-f]+|\d+)"
VECTOR_SIZE = 16  # HashMasks.cxx kVectorSize: the game's std::vector {first, last, end, allocator}


def _read(repo, rel):
    with open(os.path.join(repo, rel), encoding="utf-8") as f:
        return f.read()


class Constants:
    """Every constexpr constant a C++ source defines, evaluated the way the compiler would for the forms this code uses:
    integer literals (with u/l suffixes), references to constants defined before, + - * << | and parentheses, brace
    initialisers ({b, e} ranges, arrays of numbers or of ranges, std::array), string literals, and scoped enumerators
    (RegionKind::Camera reads as the string "Camera"). One reader for every
    number the checker takes from the code; a constant it cannot evaluate is an error when it is asked for, never a
    silent default."""

    _STATEMENT = re.compile(r"\bconstexpr\b([^;]*);", re.S)
    _DECLARATOR = re.compile(r"(k\w+)\s*(\[\])?\s*=\s*(.*)", re.S)

    def __init__(self, text):
        self.values, self.errors = {}, {}
        text = re.sub(r"/\*.*?\*/", "", re.sub(r"//[^\n]*", "", text), flags=re.S)
        for statement in self._STATEMENT.findall(text):
            for part in _top_level_split(statement):
                m = self._DECLARATOR.search(part)
                if not m or "(" in part.split("=")[0]:  # a function, not a constant
                    continue
                name, expr = m.group(1), m.group(3).strip()
                try:
                    self.values[name] = self._eval(expr)
                except (ValueError, SyntaxError, KeyError, TypeError) as e:
                    self.errors[name] = "%s: %s" % (expr, e)

    def _eval(self, expr):
        if expr.startswith('"'):
            return "".join(re.findall(r'"((?:[^"\\]|\\.)*)"', expr))
        e = re.sub(r"\b(0x[0-9A-Fa-f]+|\d+)[uUlL]+\b", r"\1", expr).replace("{", "[").replace("}", "]")
        e = re.sub(r"\b[A-Z]\w*::(\w+)\b", r'"\1"', e)
        return _evaluate(ast.parse(e, mode="eval").body, self.values)

    def __getitem__(self, name):
        if name in self.values:
            return self.values[name]
        raise ValueError("constant %s not found%s" % (name, " (%s)" % self.errors[name] if name in self.errors else ""))

    def range(self, name):
        b, e = self[name]
        return b, e


def _top_level_split(text):
    """`text` split at the commas outside any brackets, template angle brackets included (a << or >> is a shift)."""
    parts, depth, start, i = [], 0, 0, 0
    while i < len(text):
        pair = text[i:i + 2]
        if pair in ("<<", ">>"):
            i += 2
            continue
        depth += text[i] in "([{<"
        depth -= text[i] in ")]}>"
        if text[i] == "," and depth == 0:
            parts.append(text[start:i])
            start = i + 1
        i += 1
    parts.append(text[start:])
    return parts


_BINARY = {ast.Add: lambda a, b: a + b, ast.Sub: lambda a, b: a - b, ast.Mult: lambda a, b: a * b,
           ast.LShift: lambda a, b: a << b, ast.BitOr: lambda a, b: a | b}


def _evaluate(node, names):
    if isinstance(node, ast.Constant) and isinstance(node.value, (int, str)):
        return node.value
    if isinstance(node, ast.Name):
        return names[node.id]
    if isinstance(node, ast.BinOp) and type(node.op) in _BINARY:
        return _BINARY[type(node.op)](_evaluate(node.left, names), _evaluate(node.right, names))
    if isinstance(node, (ast.List, ast.Tuple)):
        return [_evaluate(x, names) for x in node.elts]
    raise ValueError("not a constant expression: %s" % ast.dump(node))


def _constants(repo, rel):
    return Constants(_read(repo, rel))


def _class_family(rtti_part, detail):
    """The table's owner pattern for every class whose RTTI name holds `rtti_part` and ends with `detail` (BattleExtras'
    E13 test): "XG::SFTK::Battle::Chara::Detail::*UniqueControlComponent"."""
    whole = _class_of_rtti(".?AV" + rtti_part + detail.lstrip("@"))
    head, _, last = whole.rpartition("::")
    return head + "::*" + last


def owns(pattern, owner):
    """Whether an extra's owner (a class, a pointee path, or a family with *) names this owner."""
    return fnmatch.fnmatchcase(owner, pattern)


def extras(repo):
    """[{part, owner, begin, end, kind}] in owner offsets; live words are listed with kind 'live'. An owner may be a
    family pattern (owns())."""
    hx = _constants(repo, "src/game/battle/BattleExtras.hxx")
    cx = _constants(repo, "src/game/battle/BattleExtras.cxx")
    tail = _constants(repo, "src/game/battle/FighterTail.hxx")
    timers = _constants(repo, "src/game/battle/ActorTimers.hxx")
    objs = _constants(repo, "src/game/battle/BattleObjects.cxx")
    flow = _constants(repo, "src/game/battle/FlowState.cxx")
    links = _constants(repo, "src/game/battle/VfxEffectLinks.hxx")
    table = addresses(repo)
    camera = _class_of_rtti(table.get("VTABLE", "objects", "cameraActor").args["rtti"])
    control = "%s->+0x%X" % (SYSTEM, objs["kControl"])
    machine = "%s->+0x%X" % (SYSTEM, objs["kFlowMachine"])
    out = []

    def add(part, owner, b, e, kind="saved"):
        out.append({"part": part, "owner": owner, "begin": b, "end": e, "kind": kind})

    add("E1", INPUT_DETAIL, hx["kInputWindowBegin"], hx["kInputWindowEnd"])
    add("E2", CHARA, tail["kFighterTailBegin"], tail["kFighterTailEnd"])
    for b, e in tail["kFighterTailLive"]:
        add("E2", CHARA, b, e, "live")
    add("E3", CHARA_ACTION, hx["kMotionBegin"], hx["kMotionEnd"])
    add("E3", CHARA_ACTION, hx["kMotionAction"], hx["kMotionAction"] + hx["kMotionActionSize"], "live")
    for owner in (CHARA, PROJECTILE):
        add("E4", owner, timers["kActorTimersBegin"], timers["kActorTimersEnd"])
    for b, e in cx["kTimeState"]:
        add("E5", TIME_STATE, b, e)
    add("E5", TEAM_RECORD, *cx.range("kTeam"))
    add("E6", control, *cx.range("kUpdateControl"))
    add("E7", MATCH, *cx.range("kFreezeLatch"))
    add("E8", VOICE, *cx.range("kVoiceState"))
    for name in ("kScene", "kPending"):
        add("E10", machine, flow[name], flow[name] + 4)
    add("E10", machine, flow["kRequest"], flow["kRequest"] + 0x1C)  # the scene request's std::string (0x1C bytes)
    for (b, e), _kind in cx["kCameraState"]:  # the kind only picks the region's masks (the motion's aim: CameraAim)
        add("E12", camera, b, e)
    for at, _kind in cx["kEmCameras"]:
        add("E12", "%s->+0x%X" % (camera, at), *cx.range("kEmCamera"))
    unique = _class_family(cx["kUniqueControlName"], cx["kBattleCharaDetail"])
    add("E13", unique, *cx.range("kUniqueSound"))
    add("E13", _class_of_rtti(cx["kUniqueControlAls"]), *cx.range("kUniqueSoundAls"))
    for name in ("kSoundControlAction", "kSoundControlChara"):
        add("E13", _class_of_rtti(cx[name]), *cx.range("kSlotSounds"))
    for word in links["kUnsavedWords"]:  # VfxEffectLinks: every Vfx object's visual (its +0x60)
        add("visual words", VFX_VISUAL, word, word + 4)
    return out


def _net_constants(repo):
    """The net:: constants HashMasks.cxx uses, from the headers that define them."""
    out = {}
    for rel in ("src/game/battle/ProjectileFacing.hxx", "src/game/battle/FighterTail.hxx",
                "src/game/battle/MotionTracks.hxx"):
        for name, value in _constants(repo, rel).values.items():
            if isinstance(value, int):
                out.setdefault(name, value)
    return out


@dataclasses.dataclass(frozen=True)
class _Vector:
    """A HashedVector of HashMasks.cxx: a std::vector at this memento offset, its elements hashed by value."""
    offset: int


def _action_holders(text):
    """HashMasks.cxx's ActionHolders(attackVector) as a function of the attack vector's offset: each Holder<layout>(holder)
    it joins, as the holder's entries vector (kHolderEntries on) and the layout's category lists 16 bytes apart from its
    listsAt, in order. None when the source has no such function."""
    body = re.search(r"ActionHolders\(std::uint32_t attackVector\)\s*\{(.*?)\n\}", text, re.S)
    entries = re.search(r"constexpr std::uint32_t kHolderEntries = %s;" % NUMBER, text)
    if not body or not entries:
        return None
    entries = int(entries.group(1), 0)
    layouts = {name: (int(at, 0), int(lists, 0)) for name, at, lists in re.findall(
        r"constexpr HolderLayout (k\w+)\{[^,]+,[^,]+,\s*%s\s*,\s*%s\s*\}" % (NUMBER, NUMBER), text)}
    holders = [(*layouts[layout], int(add, 0) if add else 0) for layout, add in re.findall(
        r"Holder<(k\w+)>\(\s*attack(?:\s*\+\s*%s)?\s*\)" % NUMBER, body.group(1))]
    return lambda first: [_Vector(first - entries + add + offset)
                          for at, lists, add in holders
                          for offset in [entries] + [at + VECTOR_SIZE * i for i in range(lists)]]


def _ranges_expr(expr, defs):
    """Evaluate a mask ranges expression of HashMasks.cxx into [(begin, end)] (memento offsets), or into [_Vector] for
    an expression of vectors (Run, a HashedVector, a Join of them). What a vector holds (Holds) decides how
    its heap elements hash, not which memento words it is, so the reader keeps only each vector's offset."""
    def his_word(x):
        return [(x + 4, x + 8)]

    def his_range(a, b):
        return [(a + 4, b + 4)]

    def one(a, b):
        return [(a, b)]

    def run(first, holds):
        return [_Vector(first + VECTOR_SIZE * i) for i in range(len(holds))]

    def whole(vectors):
        return [(v.offset, v.offset + VECTOR_SIZE) for v in vectors]

    def join(*parts):
        return [r for p in parts for r in p]

    e = re.sub(r"HashedVector\{\s*%s\s*\}" % NUMBER, r"Vector(\1)", expr)
    e = re.sub(r"std::array\{(\s*[A-Za-z]\w*(?:\s*,\s*[A-Za-z]\w*)*\s*)\}", r"(\1,)", e)  # a Holds list, not a range
    e = e.replace("std::array", "").replace("{", "[").replace("}", "]")
    e = re.sub(r"\[([^\[\](),]+),\s*([^\[\](),]+)\]", r"Range(\1, \2)", e)  # a ByteRange {begin, end}
    env = {"HisWord": his_word, "HisRange": his_range, "Range": one, "Run": run,
           "Vector": _Vector, "Whole": whole, "Join": join, "kWholeEntry": [(0, 0xFFFFFFFF)],
           **{holds: holds for holds in ("Values", "Pointers", "PointerRecords")}}
    env.update(defs)
    val = eval(e, {"__builtins__": {}}, env)  # noqa: S307 - our own source, a closed vocabulary

    def flat(v):
        if isinstance(v, (tuple, _Vector)):
            return [v]
        return [r for x in v for r in flat(x)]
    return flat(val)


def masks(repo):
    """{class: [{scope, when, ranges: [(b, e)], reason}]} in memento offsets, from HashMasks.cxx's ClassMasks. A range
    the reader cannot evaluate is an error, never an empty mask."""
    text = re.sub(r"//[^\n]*", "", _read(repo, "src/game/battle/HashMasks.cxx"))
    net = _net_constants(repo)
    text = re.sub(r"net::(k\w+)", lambda m: "0x%X" % net[m.group(1)] if m.group(1) in net else m.group(0), text)
    defs, unresolved = {}, {}
    if holders := _action_holders(text):
        defs["ActionHolders"] = holders
    for name, value in re.findall(r"constexpr std::uint32_t (k\w+)\s*=\s*%s;" % NUMBER, text):
        defs[name] = int(value, 0)
    for name, body in re.findall(r"constexpr std::array<HashedVector, \d+> (k\w+)\s*=\s*\{\{(.*?)\}\};", text, re.S):
        defs[name] = [_Vector(int(offset, 0)) for offset in re.findall(r"\{\s*%s\s*," % NUMBER, body)]
    for name, body in re.findall(r"constexpr ByteRange (k\w+)\[\]\s*=\s*\{(.*?)\};", text, re.S):
        try:
            defs[name] = _ranges_expr("[" + body + "]", defs)
        except (NameError, SyntaxError, TypeError) as e:
            unresolved[name] = str(e)  # the region masks built from casts: an error only if a class row uses one
    for name, body in re.findall(r"constexpr auto (k\w+)\s*=\s*((?:Join|Run|Whole|Range|ActionHolders|std::array\{HashedVector)[^;]*);", text, re.S):
        defs[name] = _ranges_expr(body, defs)
    groups = {}
    for name, body in re.findall(r"constexpr MaskGroup (k\w+)\[\]\s*=\s*\{(.*?)\};", text, re.S):
        groups[name] = [{"scope": scope, "when": when, "ranges": defs.get(ranges), "ranges_name": ranges,
                         "reason": re.sub(r"\"\s*\"", "", reason).strip("\" ")}
                        for scope, when, ranges, reason in re.findall(
                            r"\{MaskScope::(\w+),\s*MaskWhen::(\w+),\s*(k\w+),\s*((?:\"[^\"]*\"\s*)+|k\w+)", body, re.S)]
    out = {}
    rows = re.search(r"ClassMasks\(const BattleAddresses& a\)\s*\{(.*?)\n\}", text, re.S).group(1)
    # A row: {vftable, "label", groups[, hashed vectors, "their label"]}.
    for label, grp in re.findall(r"\{(?:o|a\.input)\.\w+,\s*\"([^\"]+)\",\s*(k\w+|\{\})\s*[,}]", rows):
        cls_groups = groups.get(grp, []) if grp != "{}" else []
        for g in cls_groups:
            if g["ranges"] is None:
                raise ValueError("HashMasks.cxx: %s's ranges %s cannot be read (%s)" %
                                 (label, g["ranges_name"], unresolved.get(g["ranges_name"], "not defined")))
        out[PREFIX + label] = cls_groups
    return out


def _class_of_rtti(name):
    """".?AVActor@Detail@Chara@Battle@SFTK@XG@@" -> "XG::SFTK::Battle::Chara::Detail::Actor"."""
    return "::".join(reversed([p for p in name[4:].rstrip("@").split("@") if p]))


def addresses(repo):
    """The battle address table (src/game/BattleAddresses.inc, tools/address_table.py)."""
    return address_table.read(os.path.join(repo, "src", "game", "BattleAddresses.inc"))


def ring_keys(repo):
    """{class: memento ring key offset}: BattleAddresses.inc's RING rows (named by their VTABLE row's RTTI name) and the
    input director's key (MementoStore.cxx's kInputDetailKey, which mementoKey.inputRecord's signature holds)."""
    table = addresses(repo)
    out = {_class_of_rtti(table.get("VTABLE", r.group, r.field).args["rtti"]): r.args["key"] for r in table.of("RING")}
    out[INPUT_DETAIL] = _constants(repo, "src/game/battle/MementoStore.cxx")["kInputDetailKey"]
    return out


def data_globals(repo):
    """{Steam VA: "group.field"}: the address table's DATA rows (globals a module owns)."""
    return {r.value("steam"): r.label for r in addresses(repo).of("DATA")}


def snapshot(repo):
    """Everything the table is checked against, in the form state_coverage.json's "declared" block stores it."""
    return {"extras": extras(repo),
            "masks": {k: [{"scope": g["scope"], "when": g["when"], "ranges": [list(r) for r in g["ranges"]]}
                          for g in v] for k, v in masks(repo).items()},
            "ring_keys": ring_keys(repo),
            "data_globals": {"0x%X" % k: v for k, v in data_globals(repo).items()}}
