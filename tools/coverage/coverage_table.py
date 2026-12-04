"""The state coverage table: the battle update's write set (facts.json from D:/sfxt-re/tools/coverage/reach.py) against
what the rollback core saves and hashes (declared.snapshot reads it from the source). Python stdlib only.

usage: python -I tools/coverage/coverage_table.py <facts.json> [--json tools/coverage/state_coverage.json]
                                                               [--md <tables.md>]

Per owner (a class, or the object a class's pointer field points at) and per 4-byte word the update writes:
  memento   the owner's memento record reads it and its restore writes it ("yes"; one side only: "record" or
            "restore"; neither: "no")
  extra     a gap-list region (E1-E9) or FlowState (E10) that holds it, or "E2 live" for one of a region's live words
  hashed    for a ring class, through the record's object -> memento map and the masks: L+P, L only, no; "owner entry"
            for a class whose memento lives in its owner's entry; "extra" for a gap region; "-" when not saved
  verdict   one of VERDICTS, by the first rule of classify() that holds
Words merge into ranges with equal columns. Globals the update writes get their own verdicts (GLOBAL_VERDICTS).
"""
import json
import os
import re
import sys
from collections import Counter
from dataclasses import dataclass

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import declared  # noqa: E402
import reviewed  # noqa: E402

REPO = os.path.normpath(os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", ".."))


class Verdict:
    """The verdicts, in report order, each with the one-line meaning the report prints."""
    MISSING = "MISSING"
    UNKNOWN = "unknown (no reader found)"
    PRESENTATION = "presentation"
    LIFECYCLE = "lifecycle (written only by constructors/destructors)"
    IMAGE_POINTER = "image pointer (vftable or static: lifecycle)"
    HEADER = "actor header"
    EXCLUDED = "excluded (E11: the replay recorder, idle offline, asserted at Bind)"
    FLOW_SCENE = "flow scene (FlowState: loads target Fight frames, exit/enter, R34)"
    RESOURCE = "resource (loaded data: lifecycle)"
    OUTSIDE = "outside the class (context mixing)"
    MEMENTO_OBJECT = "memento object (the save's own storage)"
    POINTEE = "pointee (class unknown)"
    LIVE = "live (kept by design)"
    NOT_IN_NETPLAY = reviewed.NOT_IN_NETPLAY
    NO_EFFECT_R2 = reviewed.NO_EFFECT_R2
    NO_STATE_STATIC = reviewed.NO_STATE_STATIC
    REGISTRY = "registry"
    COVERED = "covered"
    ORDER = (MISSING, NO_EFFECT_R2, NO_STATE_STATIC, NOT_IN_NETPLAY, UNKNOWN, PRESENTATION, LIFECYCLE, IMAGE_POINTER, HEADER, EXCLUDED,
             FLOW_SCENE, RESOURCE, OUTSIDE,
             MEMENTO_OBJECT, POINTEE, LIVE, REGISTRY, COVERED)
    # Listed in the JSON only as counts: their rows are bulk the table cannot name.
    COUNTED_ONLY = (POINTEE, RESOURCE, OUTSIDE)


class GlobalVerdict:
    OWNED = "covered elsewhere"
    GUARD = "init-once guard (|= bit, never cleared in the update)"
    WRITE_ONLY = "write-only in the update"
    SELF_READ = "read and written in the same functions only"
    SHARED = "read by another function"


PRESENTATION = re.compile(
    r"::(Vfx|Light|Lighting|BlackOut|View|Camera|ColorFade\w*|Decor|DecorFx|Sound|Screen|RenderPass|EventBrush|Field|"
    r"VisualComponent|VFXTargetComponent|SoundControlComponent|SoundCueSheet\w*|PostEffect\w*|HUD)(::|$)")
# Pointer fields whose pointee is known: the same object reached through two paths gets one name.
ALIASES = {
    # the update control struct: System +0x54 (BattleObjects kControl); DirectorMediator +0x3C reaches the same struct
    # (EMBER_EFFECTS_ROLLBACK.md 8.h: "System +0x54, reached through mediator +0x3C")
    declared.PREFIX + "Detail::DirectorMediator->+0x3C": declared.SYSTEM + "->+0x54",
    # Input::Director +0x54 is its Detail::Director (BattleObjects kInputDetail)
    declared.PREFIX + "Input::Director->+0x54": declared.INPUT_DETAIL,
}
EXCLUDED_OWNERS = (declared.PREFIX + "ReplayIO",)
HEADER_END = 0x54  # XG::SFTK::Actor's own fields (vftable, self weak_ptr, name, jobs, components, mediator weak_ptr)
RING_KEY_SIZE = 0x18  # GameMementoKey
RING_SLACK = 0x100  # a ring class's size bound past its key (the key is the last member: fighter +0x3704 of 0x3720)
GAMEPLAY_WEIGHT = (("Chara::", 5), ("Projectile::", 5), ("Input::", 5), ("Time::", 5), ("Match::", 5), ("Team::", 4),
                   ("Action::", 4), ("Command::", 4), ("Item", 4), ("AI::", 3), ("Detail::System", 4), ("Rank::", 2),
                   ("Training::", 1), ("Replay::", 1))


def short(cls):
    return cls.replace(declared.PREFIX, "").replace("XG::SFTK::", "")


def hexr(b, e):
    return "+0x%X..+0x%X" % (b, e) if e - b > 4 else "+0x%X" % b


def words(off, size):
    size = size if isinstance(size, int) and size > 0 else 4
    return range(off - off % 4, off + size, 4)


def _owner_of(loc, depth=0):
    k = loc[0]
    if k == "obj":
        return loc[1], loc[2]
    if k == "via":
        inner = loc[1]
        if inner[0] == "obj":
            return "%s->+0x%X" % (inner[1], inner[2]), loc[2]
        if inner[0] == "glob":
            return "*0x%X" % (inner[1] + inner[2]), loc[2]
        if inner[0] == "via" and depth < 2:
            o, off = _owner_of(inner, depth + 1)
            if o:
                return "%s->+0x%X" % (o, off), loc[2]
        return None, "through a pointer of unknown origin"
    if k == "glob":
        return "global", loc[1] + loc[2]
    if k == "idx":
        return None, "indexed (run-time index)"
    if k == "ret":
        return None, "through a call's result"
    return None, "unknown base"


def owner_of(loc):
    """(owner, offset) of a resolved location, or (None, why); aliased paths get their one name."""
    o, off = _owner_of(loc)
    return ALIASES.get(o, o), off


@dataclass(frozen=True)
class Effect:
    """One write or read fact of facts.json: [locations, [size, kind], root, [function, insn], value]."""
    loc: list
    size: object
    kind: str
    root_class: str
    function: int
    value: object

    @staticmethod
    def of(row):
        locs, rest, root, origin, value = row
        return Effect(locs[0], rest[0], rest[1] if len(rest) > 1 else "", root[1] if isinstance(root, list) else "",
                      origin[0], value)


def pointer_kind(value):
    """"image" (a vftable or static), "heap", or False for a write's value."""
    if not value or value[0] != "ptr":
        return False
    b = value[1]
    while isinstance(b, list) and b and b[0] in ("load", "vidx"):
        b = b[1]
    direct = not (isinstance(value[1], list) and value[1][0] == "load")
    return "image" if isinstance(b, list) and b and b[0] == "glob" and direct else "heap"


def cross_class(owner, writers):
    """Every writer is a named method of another class: the word reached this owner through a function several classes
    share (context mixing), so it most likely belongs to that other class's object."""
    named = [w for w in writers if "::vf" in w]
    if not named or len(named) < len(writers):
        return False
    own = owner.split("->")[0].split("::")[-1]
    return all(w.split("::vf")[0].split("::")[-1] != own and not w.startswith(("XG::SFTK::Actor::", declared.PREFIX + "Actor::"))
               for w in named)


@dataclass(frozen=True)
class Coverage:
    declared: dict
    rows: list        # one per (owner, word)
    ranges: list      # rows merged
    missing: list     # MISSING ranges, ranked
    globals: list
    leftovers: list
    unresolved: Counter
    cover: dict       # owner -> {word: (recorded, restored)}
    mmap: dict        # ring class -> {object word: memento word}
    names: dict

    def name(self, ea):
        return self.names.get("%X" % ea, "sub_%X" % ea)

    def row(self, owner, word):
        return next((r for r in self.rows if r["owner"] == owner and r["word"] == word), None)

    def ctor_unwritten(self, cls, word):
        x = next((x for x in self.leftovers if x["class"] == cls), None)
        return None if x is None else any(b <= word < e for b, e, _ in x["left"])

    def pointer_words(self):
        return [r for r in self.ranges if r["ptr"] and r["verdict"] in (Verdict.COVERED, Verdict.LIVE)]


def memento_cover(facts):
    """(owner -> {word: (recorded, restored)}, owner -> roles copied whole, class -> {object word: memento word})."""
    cover, whole, mmap = {}, {}, {}
    for m in facts["mementos"]:
        for role, rows in (("record", m["record_reads"]), ("restore", m["restore_writes"])):
            for e in map(Effect.of, rows):
                o, off = owner_of(e.loc)
                if o is None or o.endswith("::Memento") or "::Memento->" in o:
                    continue
                if e.size is None and off == 0 and "->" in o:
                    whole.setdefault(o, set()).add(role)  # a run-time sized copy of the whole pointee
                    continue
                for w in words(off, e.size):
                    rec, res = cover.setdefault(o, {}).get(w, (False, False))
                    cover[o][w] = (rec or role == "record", res or role == "restore")
        for locs, rest, _, _, _ in m["record_pairs"]:
            d, s = locs
            if d[0] == "obj" and d[1].endswith("::Memento") and s[0] == "obj":
                n = rest[0] if isinstance(rest[0], int) and rest[0] > 0 else 4
                for i in range(0, n, 4):
                    mmap.setdefault(s[1], {}).setdefault(s[2] + i - (s[2] + i) % 4, d[2] + i)
    for o, roles in whole.items():
        for w in list(cover.get(o, {})):
            rec, res = cover[o][w]
            cover[o][w] = (rec or "record" in roles, res or "restore" in roles)
    return cover, whole, mmap


class _Classifier:
    """The verdict of one written word: the first rule that holds (classify)."""

    def __init__(self, facts, snap, cover, whole, mmap):
        self.snap, self.cover, self.whole, self.mmap = snap, cover, whole, mmap
        self.ring_keys = snap["ring_keys"]
        self.extras = snap["extras"]
        self.life = {f for c in facts["ctors"].values() for f in c["funcs"]}
        self.headed = {m["cls"] for m in facts["mementos"] if m["mementoable"] == HEADER_END} | {
            r[1] for r in facts["update"]["roots"] if re.search(r"(Actor|Director|Coordinator|Manager)$", r[1])}
        self.bounds = {cls: max(c["sizes"]) for cls, c in facts["ctors"].items() if c["sizes"]}
        for cls, key in self.ring_keys.items():
            self.bounds[cls] = max(self.bounds.get(cls, 0), key + RING_KEY_SIZE + RING_SLACK)

    def memento(self, owner, w):
        rec, res = self.cover.get(owner, {}).get(w, (False, False))
        roles = self.whole.get(owner, set())
        static = reviewed.saved_static(owner, w) is not None  # a copy the record walk does not reach (reviewed.py)
        rec, res = rec or static or "record" in roles, res or static or "restore" in roles
        return {(True, True): "yes", (True, False): "record", (False, True): "restore", (False, False): "no"}[(rec, res)]

    def extra(self, owner, w):
        """(part, live) of the gap region holding the word, or None."""
        hits = [e for e in self.extras if declared.owns(e["owner"], owner) and e["begin"] <= w < e["end"]]
        live = [e for e in hits if e["kind"] == "live"]
        if live:
            return live[0]["part"], True
        return (hits[0]["part"], False) if hits else None

    def hashed(self, owner, w, memento, extra):
        if memento == "no":
            return "extra" if extra and not extra[1] else "-"
        if owner not in self.ring_keys:
            return "owner entry"
        mo = self.mmap.get(owner, {}).get(w)
        if mo is None:
            return "unmapped"
        local = peers = True
        for g in self.snap["masks"].get(owner, []):
            if any(b <= mo < e for b, e in g["ranges"]):
                peers = False
                local = local and g["scope"] != "Both"
        return {(True, True): "L+P", (True, False): "L only", (False, False): "no"}[(local, peers)]

    def classify(self, owner, w, info, memento, extra, gameplay_readers, presentation_readers):
        base = owner.split("->")[0]
        key = self.ring_keys.get(owner)
        bound = self.bounds.get(owner)
        review = reviewed.verdict(owner, w) if gameplay_readers else None  # a MISSING candidate someone has read
        rules = (
            (bound is not None and w >= bound, Verdict.OUTSIDE),
            (key is not None and key <= w < key + RING_KEY_SIZE, Verdict.REGISTRY),
            (memento != "no" or (extra is not None and not extra[1]), Verdict.COVERED),
            (extra is not None, Verdict.LIVE),
            (base.startswith(EXCLUDED_OWNERS), Verdict.EXCLUDED),
            (owner.endswith("::Memento") or "::Memento->" in owner, Verdict.MEMENTO_OBJECT),
            (bool(re.search(r"::Flow::[A-Za-z]+::[A-Za-z]+$", owner)) and "Factory" not in owner, Verdict.FLOW_SCENE),
            (owner.endswith("Resource"), Verdict.RESOURCE),
            ("->" in owner and owner not in ALIASES.values(), Verdict.POINTEE),
            (bool(PRESENTATION.search(base)) or (bool(presentation_readers) and not gameplay_readers),
             Verdict.PRESENTATION),
            (info["ptr"] == "image" and info["kinds"] == {"asg"}, Verdict.IMAGE_POINTER),
            (info["writers"] <= self.life, Verdict.LIFECYCLE),
            (w < HEADER_END and "->" not in owner and owner in self.headed, Verdict.HEADER),
            (review is not None, review and review[0]),
            (bool(gameplay_readers), Verdict.MISSING),
        )
        return next((v for cond, v in rules if cond), Verdict.UNKNOWN)


def _written(facts):
    written, unresolved = {}, Counter()
    for e in map(Effect.of, facts["update"]["writes"]):
        o, off = owner_of(e.loc)
        if o is None:
            unresolved[off] += 1
            continue
        if o == "global":
            continue
        for w in words(off, e.size):
            info = written.setdefault(o, {}).setdefault(w, {"writers": set(), "kinds": set(), "ptr": False})
            info["writers"].add(e.function)
            info["kinds"].add(e.kind)
            info["ptr"] = info["ptr"] or pointer_kind(e.value)
    return written, unresolved


def _readers(facts):
    readers = {}
    for e in map(Effect.of, facts["update"]["reads"]):
        o, off = owner_of(e.loc)
        if o is not None and o != "global":
            for w in words(off, e.size):
                readers.setdefault(o, {}).setdefault(w, set()).add((e.function, e.root_class))
    return readers


def _merge(rows):
    out, cur = [], None
    for r in rows:
        sig = (r["owner"], r["memento"], r["extra"], r["hashed"], r["verdict"], tuple(r["writers"][:3]))
        if cur and cur["sig"] == sig and r["word"] == cur["end"]:
            cur["end"] += 4
            cur["readers"] |= set(r["readers"])
            cur["ptr"] = cur["ptr"] or r["ptr"]
            continue
        cur = dict(r, sig=sig, begin=r["word"], end=r["word"] + 4, readers=set(r["readers"]))
        out.append(cur)
    for c in out:
        c.pop("sig")
        c.pop("word")
        c["readers"] = sorted(c["readers"])
    return out


def _globals(facts, snap, name):
    data = [(a, b) for _, a, b in facts["data_segments"]]
    owned = {int(k, 16): v for k, v in snap["data_globals"].items()}
    g = {}
    for e in map(Effect.of, facts["update"]["free_writes"]):
        if e.loc[0] != "glob":
            continue
        ea = e.loc[1] + e.loc[2]
        if any(a <= ea < b for a, b in data):
            info = g.setdefault(ea - ea % 4, {"writers": set(), "kinds": set(), "readers": set()})
            info["writers"].add(e.function)
            info["kinds"].add(e.kind)
    for e in map(Effect.of, facts["update"]["free_reads"]):
        if e.loc[0] == "glob":
            ea = e.loc[1] + e.loc[2]
            if ea - ea % 4 in g:
                g[ea - ea % 4]["readers"].add(e.function)
    out = []
    for ea in sorted(g):
        info = g[ea]
        others = info["readers"] - info["writers"]
        row = owned.get(ea, owned.get(ea - 4))
        verdict = (GlobalVerdict.OWNED + ": the address table's DATA row " + row if row else
                   GlobalVerdict.GUARD if info["kinds"] <= {"upd:or"} else
                   GlobalVerdict.WRITE_ONLY if not info["readers"] else
                   GlobalVerdict.SELF_READ if not others else GlobalVerdict.SHARED)
        out.append({"ea": ea, "writers": sorted(map(name, info["writers"])), "readers": sorted(map(name, others))[:6],
                    "verdict": verdict})
    return out


def _leftovers(facts, snap, cover, rows, name):
    """Per constructed class: saved words (memento or extra, not live) its constructor tree never writes."""
    upd = {}
    for r in rows:
        upd.setdefault(r["owner"], set()).add(r["word"])
    out = []
    for cls, c in sorted(facts["ctors"].items()):
        saved = {w for w, (rec, res) in cover.get(cls, {}).items() if rec or res}
        for e in snap["extras"]:
            if declared.owns(e["owner"], cls) and e["kind"] == "saved":
                saved |= set(range(e["begin"], e["end"], 4))
        for e in snap["extras"]:
            if declared.owns(e["owner"], cls) and e["kind"] == "live":
                saved -= set(range(e["begin"], e["end"], 4))
        if not saved:
            continue
        ctor = set()
        for e in map(Effect.of, c["writes"]):
            o, off = owner_of(e.loc)
            if o == cls:
                ctor |= set(words(off, e.size))
        size = max(c["sizes"]) if c["sizes"] else None
        runs = []
        for w in sorted(w for w in saved if w not in ctor and (size is None or w < size)):
            flag = w in upd.get(cls, set())
            if runs and runs[-1][1] == w and runs[-1][2] == flag:
                runs[-1][1] = w + 4
            else:
                runs.append([w, w + 4, flag])
        if runs:
            out.append({"class": cls, "ctors": [name(x) for x in c["ctors"]], "size": size, "saved_words": len(saved),
                        "ctor_words": len(ctor), "left": runs})
    return out


def build(facts, repo=REPO):
    snap = declared.snapshot(repo)
    names = facts["names"]

    def name(ea):
        return names.get("%X" % ea, "sub_%X" % ea)

    cover, whole, mmap = memento_cover(facts)
    rules = _Classifier(facts, snap, cover, whole, mmap)
    written, unresolved = _written(facts)
    readers = _readers(facts)
    rows = []
    for owner in sorted(written):
        for w in sorted(written[owner]):
            info = written[owner][w]
            seen = readers.get(owner, {}).get(w, set())
            gameplay = sorted({name(fn) for fn, root in seen if not PRESENTATION.search(root)})
            presentation = sorted({name(fn) for fn, root in seen if PRESENTATION.search(root)})
            memento = rules.memento(owner, w)
            extra = rules.extra(owner, w)
            rows.append({"owner": owner, "word": w, "writers": sorted(map(name, info["writers"])),
                         "ptr": info["ptr"], "memento": memento,
                         "extra": "" if extra is None else extra[0] + (" live" if extra[1] else ""),
                         "hashed": rules.hashed(owner, w, memento, extra),
                         "verdict": rules.classify(owner, w, info, memento, extra, gameplay, presentation),
                         "readers": gameplay[:6]})
    ranges = _merge(rows)
    missing = [dict(r, cross_class=cross_class(r["owner"], r["writers"])) for r in ranges if r["verdict"] == Verdict.MISSING]
    weight = {r["owner"]: next((wt for k, wt in GAMEPLAY_WEIGHT if k in r["owner"]), 1) for r in missing}
    missing.sort(key=lambda r: (r["cross_class"], -weight[r["owner"]], -len(r["readers"]), r["owner"], r["begin"]))
    return Coverage(declared=snap, rows=rows, ranges=ranges, missing=missing, globals=_globals(facts, snap, name),
                    leftovers=_leftovers(facts, snap, cover, rows, name), unresolved=unresolved, cover=cover,
                    mmap=mmap, names=names)


def to_json(cov, known):
    def span(r):
        return {"owner": r["owner"], "offset": r["begin"], "size": r["end"] - r["begin"], "writers": r["writers"][:4]}
    return {
        "generated_by": "tools/coverage/coverage_table.py from D:/sfxt-re/tools/coverage/reach.py facts (Steam database)",
        "declared": cov.declared,
        "ranges": [dict(span(r), memento=r["memento"], extra=r["extra"], hashed=r["hashed"], coverage=r["verdict"],
                        pointer=r["ptr"], readers=r["readers"][:4])
                   for r in cov.ranges if r["verdict"] not in Verdict.COUNTED_ONLY],
        "counted_only": {v: sum((r["end"] - r["begin"]) // 4 for r in cov.ranges if r["verdict"] == v)
                         for v in Verdict.COUNTED_ONLY},
        "globals": [{"ea": g["ea"], "writers": g["writers"][:4], "readers": g["readers"][:4], "coverage": g["verdict"]}
                    for g in cov.globals],
        "missing": [dict(span(r), readers=r["readers"][:6], cross_class=r["cross_class"]) for r in cov.missing],
        "leftovers": cov.leftovers,
        "known_findings": known,
    }


def main(argv):
    out_json = argv[argv.index("--json") + 1] if "--json" in argv else None
    out_md = argv[argv.index("--md") + 1] if "--md" in argv else None
    with open(argv[0]) as f:
        facts = json.load(f)
    import crosscheck
    import report
    cov = build(facts)
    known = crosscheck.run(cov, facts)
    if out_json:
        with open(out_json, "w", encoding="utf-8") as f:
            json.dump(to_json(cov, known), f, indent=0)
    if out_md:
        with open(out_md, "w", encoding="utf-8") as f:
            f.write(report.markdown(cov, known))
    print("ranges %d; words %s" % (len(cov.ranges), dict(Counter(r["verdict"] for r in cov.rows))))
    print("missing %d ranges, globals %d, leftovers %d classes, known %s" %
          (len(cov.missing), len(cov.globals), len(cov.leftovers), dict(Counter(k["status"] for k in known))))


if __name__ == "__main__":
    main(sys.argv[1:])
