"""The state coverage table: the battle update's write set (facts.json from D:\\sfxt-re\\tools\\coverage\\reach.py) against
what the rollback core saves and hashes (declared.py reads it from the source). Python stdlib only.

usage: python -I tools/coverage/coverage_table.py <facts.json> [--json tools/coverage/state_coverage.json]
                                                               [--md <tables.md>]

Per owner (a class, or the object a class's pointer field points at) and per 4-byte word the update writes:
  memento   the owner's memento record reads it and its restore writes it (both: "yes"; one of them: "record" or
            "restore"; neither: "no")
  extra     a gap-list region (E1-E9) or FlowState (E10) holds it, or it is one of their live words
  hashed    for the 21 ring classes, through the record's object -> memento map and HashMasks.cxx: Local / Peers;
            "owner entry" for a class whose memento lives in its owner's entry; "-" when not saved
  verdict   covered (memento or extra) | registry (a memento ring key) | presentation (a presentation class, or every
            reader of the word is one) | MISSING (gameplay class, read back by gameplay code in the update) |
            unknown (no reader found, or the owner is not a class)
Words are merged into ranges with equal columns. The same for every global the update writes.
"""
import json
import os
import re
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import declared  # noqa: E402

PRESENTATION = re.compile(
    r"::(Vfx|Light|Lighting|BlackOut|View|Camera|ColorFade\w*|Decor|DecorFx|Sound|Screen|RenderPass|EventBrush|Field|"
    r"VisualComponent|VFXTargetComponent|SoundControlComponent|SoundCueSheet\w*|PostEffect\w*|HUD)(::|$)")
RING_KEYS = {  # BattleAddresses.inc RING rows: owner class -> key offset (the ring itself: registry, not state)
    "XG::SFTK::Battle::Time::Director": 0x58, "XG::SFTK::Battle::Match::Director": 0x1CC,
    "XG::SFTK::Battle::Rank::Director": 0x118, "XG::SFTK::Battle::Replay::Director": 0x68,
    "XG::SFTK::Battle::Training::Director": 0x1DC, "XG::SFTK::Battle::View::Director": 0x11C,
    "XG::SFTK::Battle::BlackOut::Director": 0x80, "XG::SFTK::Battle::Chara::Detail::Actor": 0x3704,
    "XG::SFTK::Battle::Chara::Detail::Coordinator": 0xC0, "XG::SFTK::Battle::Projectile::Detail::Actor": 0x130,
    "XG::SFTK::Battle::Projectile::Detail::Coordinator": 0x78, "XG::SFTK::Battle::Projectile::Detail::Manager": 0xB4,
    "XG::SFTK::Battle::Vfx::Impl::Actor": 0x70, "XG::SFTK::Battle::Vfx::Impl::Container": 0x8C0,
    "XG::SFTK::Battle::Vfx::PostEffectActor": 0x58, "XG::SFTK::Battle::Team::Detail::Actor": 0x64,
    "XG::SFTK::Battle::AI::Detail::Actor": 0x21C, "XG::SFTK::Battle::ItemActor": 0x1A8,
    "XG::SFTK::Battle::ItemActor_BLR_Mask": 0x1A8, "XG::SFTK::Battle::ItemActor_BLR_Claw": 0x1A8,
    "XG::SFTK::Battle::ItemActor_CDY_Knife": 0x1A8, "XG::SFTK::Battle::Input::Detail::Director": 0x2012C,
}
MASK_LABEL = {  # HashMasks.cxx ClassMasks label -> class
    label: "XG::SFTK::Battle::" + label for label in (
        "Chara::Detail::Actor", "Projectile::Detail::Actor", "Team::Detail::Actor", "Vfx::PostEffectActor",
        "View::Director", "AI::Detail::Actor", "Training::Director", "Projectile::Detail::Manager",
        "Vfx::Impl::Container", "Input::Detail::Director", "Chara::Detail::Coordinator",
        "Projectile::Detail::Coordinator", "BlackOut::Director", "Vfx::Impl::Actor", "ItemActor", "ItemActor_BLR_Mask",
        "ItemActor_BLR_Claw", "ItemActor_CDY_Knife", "Time::Director", "Match::Director", "Rank::Director",
        "Replay::Director")}
# Globals other modules own (not a memento's job): the address table's DATA rows.
EMRANDOM_VFT = 0xE34F84  # Steam
# Pointer fields whose pointee is known: the same object reached through two paths gets one name.
ALIASES = {
    # the update control struct: System +0x54 (BattleObjects kControl); DirectorMediator +0x3C reaches the same struct
    # (EMBER_EFFECTS_ROLLBACK.md 8.h: "System +0x54, reached through mediator +0x3C")
    "XG::SFTK::Battle::Detail::DirectorMediator->+0x3C": "XG::SFTK::Battle::Detail::System->+0x54",
    # Input::Director +0x54 is its Detail::Director (BattleObjects kInputDetail)
    "XG::SFTK::Battle::Input::Director->+0x54": "XG::SFTK::Battle::Input::Detail::Director",
}
EXCLUDED_OWNERS = ("XG::SFTK::Battle::ReplayIO",)
HEADER_END = 0x54  # XG::SFTK::Actor's own fields (vftable, self weak_ptr, name, jobs, components, mediator weak_ptr)
HANDLED_GLOBALS = {
    0x1331994: "the EmRandom singleton seed: SimFrame swaps the sim stream in and out (section 4.5)",
    0x11D01F8: "EmEffect's seed: the effects module (EffectState)",
    0x11D0158: "the Eva effect manager: the effects module (EffectState)",
    0x11D1058: "the CRI cue sheet registry: BattleSound",
    0x11CD638: "Battle::ReplayIO: asserted idle at Bind (E11)",
}


def short(cls):
    return cls.replace("XG::SFTK::Battle::", "").replace("XG::SFTK::", "")


def owner_of(loc, depth=0):
    """(owner name, offset) of a resolved location, or (None, why); pointee paths known to alias a class or another
    path are named once (ALIASES)."""
    o, off = _owner_of(loc, depth)
    return ALIASES.get(o, o), off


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
        o, off = owner_of(loc[1], depth + 1) if isinstance(loc[1], list) else (None, "")
        return None, "indexed (run-time index) from %s+0x%X" % (o, off) if o else "indexed, base unknown"
    if k == "ret":
        return None, "through a pointer returned by 0x%X" % loc[1] if loc[1] else "through a call's result"
    return None, "unknown base (%s)" % (loc[1] if len(loc) > 1 else "")


def words(off, size):
    size = size if isinstance(size, int) and size > 0 else 4
    first = off - (off % 4)
    return range(first, off + size, 4)


class Table:
    def __init__(self, facts, repo):
        self.f = facts
        self.repo = repo
        self.names = facts["names"]
        self.extras = declared.extras(repo)
        self.masks = declared.masks(repo)
        self.data = facts["data_segments"]

    def name(self, ea):
        return self.names.get("%X" % ea, "sub_%X" % ea)

    def is_data(self, ea):
        return any(a <= ea < b for _, a, b in self.data)

    # -- the memento side ------------------------------------------------------------------------------------------
    def memento_cover(self):
        """owner -> {word: (record?, restore?)}, owner -> {object word: memento word}."""
        cover, mmap = {}, {}
        self.whole = {}
        for m in self.f["mementos"]:
            for role in ("record", "restore"):
                rows = m[role + "_reads"] if role == "record" else m[role + "_writes"]
                for locs, rest, root, origin, _ in rows:
                    o, off = owner_of(locs[0])
                    if o is None or o.endswith("::Memento") or "::Memento->" in o:
                        continue
                    if rest[0] is None and off == 0 and "->" in o:
                        self.whole.setdefault(o, set()).add(role)  # a run-time sized copy of the whole pointee
                        continue
                    for w in words(off, rest[0]):
                        a, b = cover.setdefault(o, {}).get(w, (False, False))
                        cover[o][w] = (a or role == "record", b or role == "restore")
            for locs, rest, root, origin, _ in m["record_pairs"]:
                d, s = locs
                if d[0] == "obj" and d[1].endswith("::Memento") and s[0] == "obj":
                    n = rest[0] if isinstance(rest[0], int) and rest[0] > 0 else 4
                    for i in range(0, n, 4):
                        mmap.setdefault(s[1], {}).setdefault(s[2] + i - (s[2] + i) % 4, d[2] + i)
        return cover, mmap

    def class_bounds(self, cover):
        """An upper bound of a class's size where one is reliable: the allocation size its constructor's callers ask
        for, or (a ring class) its memento ring key + 0x18 + 0x100 of slack (the key is the class's last member in
        every class read: fighter +0x3704 of 0x3720). A write past it was attributed through a function several classes
        share (a fallback virtual target) and belongs to another class."""
        b = {}
        for cls, c in self.f["ctors"].items():
            if c["sizes"]:
                b[cls] = max(c["sizes"])
        for cls, key in RING_KEYS.items():
            b[cls] = max(b.get(cls, 0), key + 0x18 + 0x100)
        return b

    def hashed(self, owner, word, mmap):
        if owner not in RING_KEYS:
            return "owner entry"
        mo = mmap.get(owner, {}).get(word)
        if mo is None:
            return "unmapped"
        label = next((k for k, v in MASK_LABEL.items() if v == owner), None)
        groups = self.masks.get(label, []) if label else []
        local = peers = True
        for g in groups:
            if any(b <= mo < e for b, e in (g["ranges"] or [])):
                peers = False
                if g["scope"] == "Both":
                    local = False
        return {(True, True): "L+P", (True, False): "L only", (False, False): "no", (False, True): "P?"}[(local, peers)]

    def extra_of(self, owner, word):
        hits = [e for e in self.extras if e["owner"] == owner and e["begin"] <= word < e["end"]]
        live = [e for e in hits if e["kind"] == "live"]
        if live:
            return live[0]["part"] + " live"
        return hits[0]["part"] if hits else ""

    # -- the table -------------------------------------------------------------------------------------------------
    def build(self):
        cover, mmap = self.memento_cover()
        upd = self.f["update"]
        written, unresolved = {}, []
        self.life = {f for c in self.f["ctors"].values() for f in c["funcs"]}
        self.headed = {m["cls"] for m in self.f["mementos"] if m["mementoable"] == 0x54} | {
            o for o in (r[1] for r in self.f["update"]["roots"]) if re.search(r"(Actor|Director|Coordinator|Manager)$", o)}
        self.bounds = self.class_bounds(cover)
        for locs, rest, root, origin, value in upd["writes"]:
            o, off = owner_of(locs[0])
            if o is None:
                unresolved.append({"why": off, "writer": self.name(origin[0]), "root": root[1]})
                continue
            if o == "global":
                continue
            for w in words(off, rest[0]):
                e = written.setdefault(o, {}).setdefault(w, {"writers": set(), "kinds": set(), "ptr": False})
                e["writers"].add(origin[0])
                e["kinds"].add(rest[1])
                if value and value[0] == "ptr":
                    b = value[1]
                    while isinstance(b, list) and b and b[0] in ("load", "vidx"):
                        b = b[1]
                    e["ptr"] = "image" if (isinstance(b, list) and b and b[0] == "glob" and not
                                           (isinstance(value[1], list) and value[1][0] == "load")) else "heap"
        readers = {}
        for locs, rest, root, origin, _ in upd["reads"]:
            o, off = owner_of(locs[0])
            if o is None or o == "global":
                continue
            for w in words(off, rest[0]):
                readers.setdefault(o, {}).setdefault(w, set()).add((origin[0], root[1]))
        rows = []
        for owner in sorted(written):
            base = owner.split("->")[0]
            pres_owner = bool(PRESENTATION.search(base))
            key = RING_KEYS.get(owner)
            for w in sorted(written[owner]):
                info = written[owner][w]
                cv = cover.get(owner, {}).get(w, (False, False))
                if owner in self.whole:
                    cv = ("record" in self.whole[owner] or cv[0], "restore" in self.whole[owner] or cv[1])
                mem = {(True, True): "yes", (True, False): "record", (False, True): "restore", (False, False): "no"}[cv]
                ex = self.extra_of(owner, w)
                rd_all = readers.get(owner, {}).get(w, set())
                gameplay_readers = sorted({self.name(fn) for fn, r in rd_all if not PRESENTATION.search(r)})
                pres_readers = sorted({self.name(fn) for fn, r in rd_all if PRESENTATION.search(r)})
                lifecycle = bool(info["writers"]) and info["writers"] <= self.life
                bound = self.bounds.get(owner)
                if bound is not None and w >= bound:
                    verdict = "outside the class (context mixing)"
                elif key is not None and key <= w < key + 0x18:
                    verdict = "registry"
                elif mem != "no" or (ex and "live" not in ex):
                    verdict = "covered"
                elif ex:
                    verdict = "live (kept by design)"
                elif base.startswith(EXCLUDED_OWNERS):
                    verdict = "excluded (E11: the replay recorder, idle offline, asserted at Bind)"
                elif owner.endswith("::Memento") or "::Memento->" in owner:
                    verdict = "memento object (the save's own storage)"
                elif re.search(r"::Flow::[A-Za-z]+::[A-Za-z]+$", owner) and "Factory" not in owner:
                    verdict = "flow scene (FlowState: loads target Fight frames, exit/enter, R34)"
                elif re.search(r"Resource$", owner):
                    verdict = "resource (loaded data: lifecycle)"
                elif "->" in owner and owner not in ALIASES.values():
                    verdict = "pointee (class unknown)"
                elif pres_owner or (pres_readers and not gameplay_readers):
                    verdict = "presentation"
                elif info["ptr"] == "image" and info["kinds"] == {"asg"}:
                    verdict = "image pointer (vftable or static: lifecycle)"
                elif lifecycle:
                    verdict = "lifecycle (written only by constructors/destructors)"
                elif w < HEADER_END and "->" not in owner and owner in self.headed:
                    verdict = "actor header"
                elif gameplay_readers:
                    verdict = "MISSING"
                else:
                    verdict = "unknown (no reader found)"
                hashed = self.hashed(owner, w, mmap) if mem != "no" else ("extra" if ex and "live" not in ex else "-")
                rows.append({"owner": owner, "word": w, "writers": sorted(self.name(x) for x in info["writers"]),
                             "kinds": sorted(info["kinds"]), "ptr": info["ptr"], "memento": mem, "extra": ex,
                             "hashed": hashed, "verdict": verdict, "readers": gameplay_readers[:6],
                             "presentation_readers": pres_readers[:4]})
        self.rows = rows
        self.unresolved = unresolved
        self.cover = cover
        self.mmap = mmap
        return rows

    def ranges(self):
        """Merge word rows into ranges with equal columns."""
        out = []
        cur = None
        for r in self.rows:
            sig = (r["owner"], r["memento"], r["extra"], r["hashed"], r["verdict"], tuple(r["writers"][:3]))
            if cur and cur["sig"] == sig and r["word"] == cur["end"]:
                cur["end"] += 4
                cur["readers"] |= set(r["readers"])
                cur["ptr"] = cur["ptr"] or r["ptr"]
                continue
            cur = {"sig": sig, "owner": r["owner"], "begin": r["word"], "end": r["word"] + 4, "writers": r["writers"],
                   "memento": r["memento"], "extra": r["extra"], "hashed": r["hashed"], "verdict": r["verdict"],
                   "readers": set(r["readers"]), "ptr": r["ptr"]}
            out.append(cur)
        for c in out:
            c.pop("sig")
            c["readers"] = sorted(c["readers"])
        return out

    # -- globals ---------------------------------------------------------------------------------------------------
    def globals_(self):
        upd = self.f["update"]
        g = {}
        for locs, rest, fn, origin, value in upd["free_writes"]:
            loc = locs[0]
            if loc[0] != "glob":
                continue
            ea = loc[1] + loc[2]
            if not self.is_data(ea):
                continue
            e = g.setdefault(ea - ea % 4, {"writers": set(), "kinds": set(), "values": set(), "readers": set()})
            e["writers"].add(origin[0])
            e["kinds"].add(rest[1])
            if value is not None:
                e["values"].add(str(value)[:40])
        for locs, rest, fn, origin, _ in upd["free_reads"]:
            loc = locs[0]
            if loc[0] == "glob":
                ea = loc[1] + loc[2]
                ea -= ea % 4
                if ea in g:
                    g[ea]["readers"].add(origin[0])
        out = []
        for ea in sorted(g):
            e = g[ea]
            others = e["readers"] - e["writers"]
            if ea in HANDLED_GLOBALS or (ea - 4) in HANDLED_GLOBALS:
                verdict = "covered elsewhere: " + HANDLED_GLOBALS.get(ea, HANDLED_GLOBALS.get(ea - 4))
            elif e["kinds"] <= {"upd:or"}:
                verdict = "init-once guard (|= bit, never cleared in the update)"
            elif not e["readers"]:
                verdict = "write-only in the update"
            elif not others:
                verdict = "read and written in the same functions only"
            else:
                verdict = "read by another function"
            out.append({"ea": ea, "writers": sorted(self.name(x) for x in e["writers"]),
                        "readers": sorted(self.name(x) for x in others)[:6], "kinds": sorted(e["kinds"]),
                        "verdict": verdict})
        return out

    # -- heap leftovers, pointer words -----------------------------------------------------------------------------
    def saved_words(self, owner):
        """Words a save puts back for this owner: memento-restored (or recorded) and extras (not their live words)."""
        out = set()
        for w, (rec, res) in self.cover.get(owner, {}).items():
            if rec or res:
                out.add(w)
        for e in self.extras:
            if e["owner"] == owner and e["kind"] == "saved":
                out |= set(range(e["begin"], e["end"], 4))
        for e in self.extras:
            if e["owner"] == owner and e["kind"] == "live":
                out -= set(range(e["begin"], e["end"], 4))
        return out

    def leftovers(self):
        """Per constructed class: saved words its constructor never writes."""
        upd_written = {}
        for r in self.rows:
            upd_written.setdefault(r["owner"], set()).add(r["word"])
        out = []
        for cls, c in sorted(self.f["ctors"].items()):
            saved = self.saved_words(cls)
            if not saved:
                continue
            ctor = set()
            for locs, rest, root, origin, _ in c["writes"]:
                o, off = owner_of(locs[0])
                if o == cls:
                    ctor |= set(words(off, rest[0] if isinstance(rest[0], int) else 4))
            size = max(c["sizes"]) if c["sizes"] else None
            left = sorted(w for w in saved if w not in ctor and (size is None or w < size))
            if not left:
                continue
            runs = []
            for w in left:
                flag = w in upd_written.get(cls, set())
                if runs and runs[-1][1] == w and runs[-1][2] == flag:
                    runs[-1][1] = w + 4
                else:
                    runs.append([w, w + 4, flag])
            out.append({"class": cls, "ctors": [self.name(x) for x in c["ctors"]], "size": size,
                        "saved_words": len(saved), "ctor_words": len(ctor), "left": runs})
        return out

    def pointer_words(self):
        return [r for r in self.ranges() if r["ptr"] and r["verdict"] in ("covered", "live (kept by design)")]

    # -- cross-check against what the lab and the determinism runs found ------------------------------------------
    def row(self, owner, word):
        for r in self.rows:
            if r["owner"] == owner and r["word"] == word:
                return r
        return None

    def ctor_unwritten(self, cls, word):
        for x in self.left:
            if x["class"] == cls:
                return any(b <= word < e for b, e, _ in x["left"])
        return None

    def known_findings(self):
        S = "XG::SFTK::Battle::"
        control = S + "Detail::System->+0x54"
        chara, action = S + "Chara::Detail::Actor", S + "Chara::Detail::ActionComponent"
        out = []

        def add(fid, source, claim, ok, evidence):
            out.append({"id": fid, "source": source, "claim": claim,
                        "status": "reproduced" if ok is True else ("partly" if ok == "partly" else "missed"),
                        "evidence": evidence})

        def unsaved_written(owner, word):
            r = self.row(owner, word)
            return r is not None and r["memento"] == "no" and not r["extra"], r

        for word, label in ((0x34, "[13] the slow-motion counter"), (0x38, "[14] the divider"),
                            (0x3C, "[15] the flag bits")):
            ok, r = unsaved_written(control, word)
            add("lab-control-%X" % word, "EMBER_ROLLBACK_INGAME Results",
                "update control %s (System +0x54 -> +0x%X) is written and in no save" % (label, word), ok,
                "written by %s, verdict %s" % (", ".join(r["writers"][:3]), r["verdict"]) if r else
                "no write attributed to System->+0x54 +0x%X" % word)
        cont = S + "Vfx::Impl::Container"
        unlinkers = sorted({w for wd in range(0x87C, 0x884, 4) for w in (self.row(cont, wd) or {}).get("writers", [])})
        add("lab-vfx-unlink", "EMBER_ROLLBACK_INGAME Results (OPEN)",
            "a Vfx object leaves its container's live list (+0x87C {head, size}) outside the reclaim (slot 14)",
            "partly" if unlinkers else False,
            "writers of Container +0x87C..+0x884: " + (", ".join(unlinkers) if unlinkers else "none attributed"))
        decorfx = [r for r in self.rows if r["owner"] == S + "DecorFx::Detail::Actor"]
        add("lab-decorfx", "EMBER_ROLLBACK_INGAME Results", "DecorFx actors (stage effects) are in no memento",
            bool(decorfx) and all(r["memento"] == "no" for r in decorfx),
            "%d DecorFx::Detail::Actor words written, %d in a memento" %
            (len(decorfx), sum(1 for r in decorfx if r["memento"] != "no")))
        for word, cid in ((0x1C48, "C1a"), (0x36A4, "C1b"), (0x371C, "C1c")):
            u = self.ctor_unwritten(chara, word)
            add("det-%s" % cid, "EMBER_DETERMINISM C1",
                "fighter +0x%X is never written by the constructor (heap leftover in the E2 tail)" % word,
                u is True, "constructor writes it" if u is False else ("listed as a leftover" if u else
                                                                        "no constructor facts for the fighter"))
        for blk, cid in ((0x8D4, "C3-unwritten"),):
            u = self.ctor_unwritten(action, 0x5C0 + blk)
            add("det-%s" % cid, "EMBER_DETERMINISM C3",
                "motion block +0x%X (ActionComponent +0x%X) is never written by the constructor" % (blk, 0x5C0 + blk),
                u is True, "listed as a leftover" if u else ("constructor writes it" if u is False else
                                                             "no constructor facts for the ActionComponent"))
        inv = {m: o for o, m in self.mmap.get(chara, {}).items()}
        objw = [inv.get(m) for m in (0x1D24, 0x1D28)]
        if all(w is not None for w in objw):
            u = [self.ctor_unwritten(chara, w) for w in objw]
            r = [self.row(chara, w) for w in objw]
            add("det-C5", "EMBER_DETERMINISM C5",
                "fighter memento +0x1D24..+0x1D2C holds garbage at frame 0 and is written by the first update",
                all(u) and all(r), "memento +0x1D24/+0x1D28 = fighter +0x%X/+0x%X; constructor writes them: %s; update "
                "writes them: %s" % (objw[0], objw[1], [not x for x in u], [bool(x) for x in r]))
        else:
            add("det-C5", "EMBER_DETERMINISM C5",
                "fighter memento +0x1D24..+0x1D2C holds garbage at frame 0 and is written by the first update", False,
                "the record's object -> memento map has no entry for memento +0x1D24")
        ptrs = [r for r in self.rows if r["owner"] == action and r["ptr"] and 0x5C0 + 0x820 <= r["word"] < 0x5C0 + 0x8C0]
        add("det-C2C3-pointers", "EMBER_DETERMINISM C2/C3",
            "motion block pointer words (+0x820.., the Action shared_ptr +0x8B4) are written by the update",
            "partly" if ptrs else False, "pointer words found: " + ", ".join("+0x%X" % (r["word"] - 0x5C0) for r in ptrs[:12]))
        seeds = []
        for cls, c in self.f["ctors"].items():
            for locs, rest, root, origin, value in c["writes"]:
                o, off = owner_of(locs[0])
                if o == cls and value and str(EMRANDOM_VFT) in json.dumps(value):
                    seeds.append("%s +0x%X" % (short(cls), off + 4))
        add("det-C6", "EMBER_DETERMINISM C6",
            "the EmRandom seeds embedded in battle objects are the fighters' +0x1C2C (constructor writes the vftable at "
            "+0x1C28), AI::Detail::Actor +0x214, Decor::RemixComponent +0x2C; none in projectiles",
            "partly" if seeds else False, "constructors storing the EmRandom vftable: " + ", ".join(sorted(set(seeds))))
        for part in ("E1", "E2", "E3", "E4", "E5", "E6", "E7", "E8", "E9"):
            regs = [e for e in self.extras if e["part"] == part and e["kind"] == "saved"]
            hits = [r for r in self.rows if r["extra"] == part]
            in_mem = [r for r in hits if r["memento"] != "no"]
            if part == "E9":
                add("fr-E9", "BattleExtras E9", "embedded seeds: written, not in a memento",
                    "partly" if seeds else False, "found by constructor scan above (the update's EmRandom draws go "
                    "through EmRandom's own methods: an object's seed word is written by XG::Eva::EmRandom code)")
                continue
            ok = bool(hits) and len(in_mem) < len(hits)
            add("fr-" + part, "BattleExtras " + part, "%s regions are written by the update and not in a memento" %
                part, ok if regs else False,
                "%d words written in the region, %d of them also in a memento%s" %
                (len(hits), len(in_mem), "" if regs else " (owner not attributable)"))
        return out


GAMEPLAY_WEIGHT = (("Chara::", 5), ("Projectile::", 5), ("Input::", 5), ("Time::", 5), ("Match::", 5), ("Team::", 4),
                   ("Action::", 4), ("Command::", 4), ("Item", 4), ("AI::", 3), ("Detail::System", 4), ("Rank::", 2),
                   ("Training::", 1), ("Replay::", 1))


def weight(owner):
    return next((w for k, w in GAMEPLAY_WEIGHT if k in owner), 1)


def cross_class(owner, writers):
    """Every writer is a named method of another class: the word reached this owner through a function several classes
    share (context mixing), so it most likely belongs to that other class's object."""
    named = [w for w in writers if "::vf" in w]
    if not named or len(named) < len(writers):
        return False
    own = owner.split("->")[0].split("::")[-1]
    return all(w.split("::vf")[0].split("::")[-1] != own and not w.startswith(("XG::SFTK::Actor::", "XG::SFTK::Battle::Actor::"))
               for w in named)


def hexr(b, e):
    return "+0x%X..+0x%X" % (b, e) if e - b > 4 else "+0x%X" % b


def build_all(facts, repo):
    t = Table(facts, repo)
    t.build()
    rng = t.ranges()
    t.left = t.leftovers()
    glob = t.globals_()
    known = t.known_findings()
    missing = [r for r in rng if r["verdict"] == "MISSING"]
    for r in missing:
        r["cross_class"] = cross_class(r["owner"], r["writers"])
    missing.sort(key=lambda r: (r["cross_class"], -weight(r["owner"]), -len(r["readers"]), r["owner"], r["begin"]))
    return t, rng, glob, known, missing


def to_json(t, rng, glob, known, missing):
    return {
        "generated_by": "tools/coverage/coverage_table.py from D:/sfxt-re/tools/coverage/reach.py facts (Steam database)",
        "declared": {"extras": t.extras, "masks": {k: [{"scope": g["scope"], "ranges": g["ranges"]} for g in v]
                                                   for k, v in t.masks.items()}},
        "ranges": [{"owner": r["owner"], "offset": r["begin"], "size": r["end"] - r["begin"], "writers": r["writers"][:4],
                    "memento": r["memento"], "extra": r["extra"], "hashed": r["hashed"], "coverage": r["verdict"],
                    "pointer": r["ptr"], "readers": r["readers"][:4]} for r in rng
                   if not r["verdict"].startswith(("pointee", "resource", "outside"))],
        "counted_only": {v: sum((r["end"] - r["begin"]) // 4 for r in rng if r["verdict"].startswith(v))
                         for v in ("pointee", "resource", "outside")},
        "globals": [{"ea": g["ea"], "writers": g["writers"][:4], "readers": g["readers"][:4], "coverage": g["verdict"]}
                    for g in glob],
        "missing": [{"owner": r["owner"], "offset": r["begin"], "size": r["end"] - r["begin"],
                     "writers": r["writers"][:4], "readers": r["readers"][:6], "cross_class": r["cross_class"]}
                    for r in missing],
        "leftovers": t.left,
        "known_findings": known,
    }


def main(argv):
    facts_path = argv[0]
    out_json, out_md = None, None
    if "--json" in argv:
        out_json = argv[argv.index("--json") + 1]
    if "--md" in argv:
        out_md = argv[argv.index("--md") + 1]
    repo = os.path.normpath(os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", ".."))
    with open(facts_path) as f:
        facts = json.load(f)
    t, rng, glob, known, missing = build_all(facts, repo)
    data = to_json(t, rng, glob, known, missing)
    if out_json:
        with open(out_json, "w", encoding="utf-8") as f:
            json.dump(data, f, indent=0)
    if out_md:
        import report
        with open(out_md, "w", encoding="utf-8") as f:
            f.write(report.markdown(t, rng, glob, known, missing, facts))
    from collections import Counter
    print("ranges %d; words %s" % (len(rng), dict(Counter(r["verdict"] for r in t.rows))))
    print("missing %d ranges, globals %d, leftovers %d classes, known %s" %
          (len(missing), len(glob), len(t.left), dict(Counter(k["status"] for k in known))))


if __name__ == "__main__":
    main(sys.argv[1:])
