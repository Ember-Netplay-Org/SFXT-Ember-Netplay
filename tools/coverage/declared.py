"""What the code says it saves and hashes, read from the source: the gap list (BattleExtras, E1-E9), FlowState, the
hash masks (HashMasks.cxx), the memento ring keys and the globals other modules own (BattleAddresses.inc). Python
stdlib only; every number comes from the C++ files, so the checker notices when the code changes and the table does
not. snapshot() is the one form both the table and the checker use.

Owners are named the way state_coverage.json names them: a class's full RTTI name, or a pointee path such as
"XG::SFTK::Battle::Detail::System->+0x54" (the object a pointer field of that class points at).
"""
import dataclasses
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
NUMBER = r"(0x[0-9A-Fa-f]+|\d+)"
VECTOR_SIZE = 16  # HashMasks.cxx kVectorSize: the game's std::vector {first, last, end, allocator}


def _read(repo, rel):
    with open(os.path.join(repo, rel), encoding="utf-8") as f:
        return f.read()


def _const(text, name):
    """A constant `name = <number>` or `name = <another constant of text> + <number>`."""
    m = re.search(r"\b%s\s*=\s*(?:(k\w+)\s*\+\s*)?%s" % (re.escape(name), NUMBER), text)
    if not m:
        raise ValueError("constant %s not found" % name)
    return (_const(text, m.group(1)) if m.group(1) else 0) + int(m.group(2), 0)


def _range_const(text, name):
    m = re.search(r"\b%s(?:\[\])?\s*=\s*\{%s,\s*%s\}" % (re.escape(name), NUMBER, NUMBER), text)
    if not m:
        raise ValueError("range %s not found" % name)
    return int(m.group(1), 0), int(m.group(2), 0)


def _pairs(text, array):
    body = re.search(r"%s\[\]\s*=\s*\{(.*?)\};" % re.escape(array), text, re.S).group(1)
    return [(int(b, 0), int(e, 0)) for b, e in re.findall(r"\{%s,\s*%s\}" % (NUMBER, NUMBER), body)]


def extras(repo):
    """[{part, owner, begin, end, kind}] in owner offsets; live words are listed with kind 'live'."""
    hx = _read(repo, "src/game/battle/BattleExtras.hxx")
    cx = _read(repo, "src/game/battle/BattleExtras.cxx")
    tail = _read(repo, "src/game/battle/FighterTail.hxx")
    timers = _read(repo, "src/game/battle/ActorTimers.hxx")
    objs = _read(repo, "src/game/battle/BattleObjects.cxx")
    flow = _read(repo, "src/game/battle/FlowState.cxx")
    control = "%s->+0x%X" % (SYSTEM, _const(objs, "kControl"))
    machine = "%s->+0x%X" % (SYSTEM, _const(objs, "kFlowMachine"))
    out = []

    def add(part, owner, b, e, kind="saved"):
        out.append({"part": part, "owner": owner, "begin": b, "end": e, "kind": kind})

    add("E1", INPUT_DETAIL, _const(hx, "kInputWindowBegin"), _const(hx, "kInputWindowEnd"))
    add("E2", CHARA, _const(tail, "kFighterTailBegin"), _const(tail, "kFighterTailEnd"))
    for b, e in _pairs(tail, "kFighterTailLive"):
        add("E2", CHARA, b, e, "live")
    add("E3", CHARA_ACTION, _const(hx, "kMotionBegin"), _const(hx, "kMotionEnd"))
    action = _const(hx, "kMotionAction")
    add("E3", CHARA_ACTION, action, action + _const(hx, "kMotionActionSize"), "live")
    for owner in (CHARA, PROJECTILE):
        add("E4", owner, _const(timers, "kActorTimersBegin"), _const(timers, "kActorTimersEnd"))
    for b, e in _pairs(cx, "kTimeState"):
        add("E5", TIME_STATE, b, e)
    add("E5", TEAM_RECORD, *_range_const(cx, "kTeam"))
    add("E6", control, *_range_const(cx, "kUpdateControl"))
    add("E7", MATCH, *_range_const(cx, "kFreezeLatch"))
    add("E8", VOICE, *_range_const(cx, "kVoiceState"))
    for name in ("kScene", "kPending"):
        add("E10", machine, _const(flow, name), _const(flow, name) + 4)
    request = _const(flow, "kRequest")
    add("E10", machine, request, request + 0x1C)  # the scene request's std::string (FlowState saves 0x1C bytes)
    return out


def _net_constants(repo):
    """The net:: constants HashMasks.cxx uses, from the headers that define them."""
    out = {}
    for rel in ("src/game/battle/ProjectileFacing.hxx", "src/game/battle/FighterTail.hxx",
                "src/game/battle/MotionTracks.hxx"):
        for name, value in re.findall(r"\b(k\w+)\s*=\s*%s\b" % NUMBER, _read(repo, rel)):
            out.setdefault(name, int(value, 0))
    return out


@dataclasses.dataclass(frozen=True)
class _Vector:
    """A HashedVector of HashMasks.cxx: a std::vector at this memento offset, its elements hashed by value."""
    offset: int


def _ranges_expr(expr, defs):
    """Evaluate a mask ranges expression of HashMasks.cxx into [(begin, end)] (memento offsets), or into [_Vector] for
    an expression of vectors (VectorsAt, a Join of them)."""
    def his_word(x):
        return [(x + 4, x + 8)]

    def his_range(a, b):
        return [(a + 4, b + 4)]

    def one(a, b):
        return [(a, b)]

    def vectors_at(n, first):
        return [_Vector(first + VECTOR_SIZE * i) for i in range(n)]

    def whole(vectors):
        return [(v.offset, v.offset + VECTOR_SIZE) for v in vectors]

    def join(*parts):
        return [r for p in parts for r in p]

    e = re.sub(r"VectorsAt<(\d+)>\(", r"VectorsAt(\1, ", expr)
    e = e.replace("{", "[").replace("}", "]")
    e = re.sub(r"\[([^\[\](),]+),\s*([^\[\](),]+)\]", r"Range(\1, \2)", e)  # a ByteRange {begin, end}
    env = {"HisWord": his_word, "HisRange": his_range, "Range": one, "VectorsAt": vectors_at, "Whole": whole,
           "Join": join, "kWholeEntry": [(0, 0xFFFFFFFF)]}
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
    for name, value in re.findall(r"constexpr std::uint32_t (k\w+)\s*=\s*%s;" % NUMBER, text):
        defs[name] = int(value, 0)
    for name, body in re.findall(r"constexpr std::array<HashedVector, \d+> (k\w+)\s*=\s*\{\{(.*?)\}\};", text, re.S):
        defs[name] = [_Vector(int(offset, 0)) for offset in re.findall(r"\{\s*%s\s*," % NUMBER, body)]
    for name, body in re.findall(r"constexpr ByteRange (k\w+)\[\]\s*=\s*\{(.*?)\};", text, re.S):
        try:
            defs[name] = _ranges_expr("[" + body + "]", defs)
        except (NameError, SyntaxError, TypeError) as e:
            unresolved[name] = str(e)  # the region masks built from casts: an error only if a class row uses one
    for name, body in re.findall(r"constexpr auto (k\w+)\s*=\s*((?:Join|VectorsAt|Whole|Range)[^;]*);", text, re.S):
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
    out[INPUT_DETAIL] = _const(_read(repo, "src/game/battle/MementoStore.cxx"), "kInputDetailKey")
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
