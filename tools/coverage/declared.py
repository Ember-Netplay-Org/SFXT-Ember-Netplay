"""What the code says it saves and hashes, read from the source: the gap list (BattleExtras, E1-E9), FlowState and
the hash masks (HashMasks.cxx). Python stdlib only; every number comes from the C++ files, so the checker notices
when the code changes and the table does not.

Owners are named the way state_coverage.json names them: a class's full RTTI name, or a pointee path such as
"XG::SFTK::Battle::Detail::System->+0x54" (the object a pointer field of that class points at).
"""
import os
import re

SYSTEM = "XG::SFTK::Battle::Detail::System"
CHARA = "XG::SFTK::Battle::Chara::Detail::Actor"
CHARA_ACTION = "XG::SFTK::Battle::Chara::Detail::ActionComponent"
PROJECTILE = "XG::SFTK::Battle::Projectile::Detail::Actor"
INPUT_DETAIL = "XG::SFTK::Battle::Input::Detail::Director"
MATCH = "XG::SFTK::Battle::Match::Director"
TIME_STATE = "time state (DirectorMediator slot 13)"
TEAM_RECORD = "time state team record (+0x74 vector, 0x304 each)"
VOICE = "fighter voice component (C 0x4FC680)"


def _read(repo, rel):
    with open(os.path.join(repo, rel), encoding="utf-8") as f:
        return f.read()


def _const(text, name):
    m = re.search(r"\b%s\s*=\s*(0x[0-9A-Fa-f]+|\d+)" % re.escape(name), text)
    if not m:
        raise ValueError("constant %s not found" % name)
    return int(m.group(1), 0)


def _range_const(text, name):
    m = re.search(r"\b%s(?:\[\])?\s*=\s*\{(0x[0-9A-Fa-f]+|\d+),\s*(0x[0-9A-Fa-f]+|\d+)\}" % re.escape(name), text)
    if not m:
        raise ValueError("range %s not found" % name)
    return (int(m.group(1), 0), int(m.group(2), 0))


def extras(repo):
    """[{part, owner, begin, end, kind}] in owner offsets; live words are listed with kind 'live'."""
    hx = _read(repo, "src/game/battle/BattleExtras.hxx")
    cx = _read(repo, "src/game/battle/BattleExtras.cxx")
    tail = _read(repo, "src/game/battle/FighterTail.hxx")
    timers = _read(repo, "src/game/battle/ActorTimers.hxx")
    team = _read(repo, "src/game/battle/TeamResults.hxx")
    objs = _read(repo, "src/game/battle/BattleObjects.cxx")
    flow = _read(repo, "src/game/battle/FlowState.cxx")
    out = []

    def add(part, owner, b, e, kind="saved"):
        out.append({"part": part, "owner": owner, "begin": b, "end": e, "kind": kind})

    add("E1", INPUT_DETAIL, _const(hx, "kInputWindowBegin"), _const(hx, "kInputWindowEnd"))
    tb, te = _const(tail, "kFighterTailBegin"), _const(tail, "kFighterTailEnd")
    add("E2", CHARA, tb, te)
    live = re.search(r"kFighterTailLive\[\]\s*=\s*\{(.*?)\};", tail, re.S).group(1)
    for b, e in re.findall(r"\{(0x[0-9A-Fa-f]+),\s*(0x[0-9A-Fa-f]+)\}", live):
        add("E2", CHARA, int(b, 16), int(e, 16), "live")
    mb, me = _const(hx, "kMotionBegin"), _const(hx, "kMotionEnd")
    ma, mas = _const(hx, "kMotionAction"), _const(hx, "kMotionActionSize")
    add("E3", CHARA_ACTION, mb, me)
    add("E3", CHARA_ACTION, ma, ma + mas, "live")
    ab, ae = _const(timers, "kActorTimersBegin"), _const(timers, "kActorTimersEnd")
    add("E4", CHARA, ab, ae)
    add("E4", PROJECTILE, ab, ae)
    ts = re.search(r"kTimeState\[\]\s*=\s*\{(.*?)\};", cx, re.S).group(1)
    for b, e in re.findall(r"\{(0x[0-9A-Fa-f]+),\s*(0x[0-9A-Fa-f]+)\}", ts):
        add("E5", TIME_STATE, int(b, 16), int(e, 16))
    tb2, te2 = _range_const(cx, "kTeam")
    add("E5", TEAM_RECORD, tb2, te2)
    control = _const(objs, "kControl")
    pb, pe = _range_const(cx, "kPauseMasks")
    add("E6", "%s->+0x%X" % (SYSTEM, control), pb, pe)
    fb, fe = _range_const(cx, "kFreezeLatch")
    add("E7", MATCH, fb, fe)
    vb, ve = _range_const(cx, "kVoiceState")
    add("E8", VOICE, vb, ve)
    machine = _const(objs, "kFlowMachine")
    owner = "%s->+0x%X" % (SYSTEM, machine)
    add("E10", owner, _const(flow, "kScene"), _const(flow, "kScene") + 4)
    add("E10", owner, _const(flow, "kPending"), _const(flow, "kPending") + 4)
    req = _const(flow, "kRequest")
    add("E10", owner, req, req + 0x1C)
    _ = team  # kTeams / kTeamSize locate the team records inside the time state; their owner name says so
    return out


def _ranges_expr(expr, defs):
    """Evaluate a mask ranges expression of HashMasks.cxx into [(begin, end)] (memento offsets)."""
    def HisWord(x):
        return [(x + 4, x + 8)]

    def HisRange(a, b):
        return [(a + 4, b + 4)]

    def Range(a, b):
        return [(a, b)]

    def Vectors(n, first):
        return [(first + 16 * i, first + 16 * i + 16) for i in range(n)]

    def Join(*parts):
        return [r for p in parts for r in p]

    e = re.sub(r"Vectors<(\d+)>\(", r"Vectors(\1, ", expr)
    e = e.replace("{", "[").replace("}", "]")
    e = re.sub(r"\[(0x[0-9A-Fa-f]+|\d+),\s*(0x[0-9A-Fa-f]+|\d+)\]", r"Range(\1, \2)", e)
    env = {"HisWord": HisWord, "HisRange": HisRange, "Range": Range, "Vectors": Vectors, "Join": Join,
           "kWholeEntry": [(0, 0xFFFFFFFF)]}
    env.update(defs)
    val = eval(e, {"__builtins__": {}}, env)  # noqa: S307 - our own source, a closed vocabulary

    def flat(v):
        if isinstance(v, tuple):
            return [v]
        out = []
        for x in v:
            out.extend(flat(x))
        return out
    return flat(val)


def masks(repo):
    """{class display name: [{scope, when, ranges: [(b, e)], reason}]} in memento offsets, from HashMasks.cxx."""
    text = _read(repo, "src/game/battle/HashMasks.cxx")
    text = re.sub(r"//[^\n]*", "", text)
    defs = {}
    for name, body in re.findall(r"constexpr ByteRange (k\w+)\[\]\s*=\s*\{(.*?)\};", text, re.S):
        try:
            defs[name] = _ranges_expr("[" + body + "]", defs)
        except Exception:  # noqa: BLE001 - computed from other constants (kMotionActionWords): skipped
            pass
    for name, body in re.findall(r"constexpr auto (k\w+)\s*=\s*((?:Join|Vectors|Range)[^;]*);", text, re.S):
        defs[name] = _ranges_expr(body, defs)
    groups = {}
    for name, body in re.findall(r"constexpr MaskGroup (k\w+)\[\]\s*=\s*\{(.*?)\};", text, re.S):
        rows = []
        for scope, when, ranges, reason in re.findall(
                r"\{MaskScope::(\w+),\s*MaskWhen::(\w+),\s*(k\w+),\s*((?:\"[^\"]*\"\s*)+|k\w+)", body, re.S):
            rows.append({"scope": scope, "when": when, "ranges": defs.get(ranges),
                         "ranges_name": ranges, "reason": re.sub(r"\"\s*\"", "", reason).strip("\" ")})
        groups[name] = rows
    out = {}
    cm = re.search(r"ClassMasks\(const BattleAddresses& a\)\s*\{(.*?)\n\}", text, re.S).group(1)
    for _, label, grp in re.findall(r"\{(?:o|a\.input)\.(\w+),\s*\"([^\"]+)\",\s*(k\w+|\{\})\}", cm):
        out[label] = groups.get(grp, []) if grp != "{}" else []
    return out
