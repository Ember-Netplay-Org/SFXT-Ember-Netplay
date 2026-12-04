"""What the lab (EMBER_ROLLBACK_INGAME.md "Results") and the determinism runs (EMBER_DETERMINISM.md) found, checked
against the coverage table: the measure of how far the table can be trusted. Each claim is a small check returning a
Status and its evidence. Python stdlib only."""
import json

import declared
from coverage_table import short


class Status:
    REPRODUCED = "reproduced"
    PARTLY = "partly"
    MISSED = "missed"


CONTROL = declared.SYSTEM + "->+0x54"
CONTAINER = declared.PREFIX + "Vfx::Impl::Container"
DECORFX = declared.PREFIX + "DecorFx::Detail::Actor"
CONTAINER_LIST = range(0x87C, 0x884, 4)   # the live list {head, size} (container slot 14, S 0x87B720)
MOTION = 0x5C0                            # the motion block inside the ActionComponent (E3)


def _control_word(cov, word, label):
    r = cov.row(CONTROL, word)
    ok = r is not None and r["memento"] == "no" and not r["extra"]
    return (Status.REPRODUCED if ok else Status.MISSED,
            "written by %s, verdict %s" % (", ".join(r["writers"][:3]), r["verdict"]) if r else
            "no write attributed to System->+0x54 +0x%X (%s)" % (word, label))


def _vfx_unlink(cov):
    writers = sorted({w for wd in CONTAINER_LIST for w in (cov.row(CONTAINER, wd) or {}).get("writers", [])})
    return (Status.PARTLY if writers else Status.MISSED,
            "writers of Container +0x87C..+0x884: " + (", ".join(writers) if writers else "none attributed"))


def _decorfx(cov):
    rows = [r for r in cov.rows if r["owner"] == DECORFX]
    saved = sum(1 for r in rows if r["memento"] != "no")
    return (Status.REPRODUCED if rows and not saved else Status.MISSED,
            "%d DecorFx::Detail::Actor words written, %d in a memento" % (len(rows), saved))


def _leftover(cov, cls, word):
    u = cov.ctor_unwritten(cls, word)
    return (Status.REPRODUCED if u else Status.MISSED,
            "listed as a leftover" if u else ("constructor writes it" if u is False else "no constructor facts"))


def _c5(cov):
    inverse = {m: o for o, m in cov.mmap.get(declared.CHARA, {}).items()}
    words = [inverse.get(m) for m in (0x1D24, 0x1D28)]
    if None in words:
        return Status.MISSED, "the record's object -> memento map has no entry for memento +0x1D24"
    unwritten = [cov.ctor_unwritten(declared.CHARA, w) for w in words]
    updated = [cov.row(declared.CHARA, w) is not None for w in words]
    return (Status.REPRODUCED if all(unwritten) and all(updated) else Status.MISSED,
            "memento +0x1D24/+0x1D28 = fighter +0x%X/+0x%X; constructor leaves them: %s; update writes them: %s" %
            (words[0], words[1], unwritten, updated))


def _motion_pointers(cov):
    found = [r for r in cov.rows if r["owner"] == declared.CHARA_ACTION and r["ptr"]
             and MOTION + 0x820 <= r["word"] < MOTION + 0x8C0]
    return (Status.PARTLY if found else Status.MISSED,
            "pointer words found: " + ", ".join("+0x%X" % (r["word"] - MOTION) for r in found[:12]))


def _seeds(facts):
    from coverage_table import REPO, Effect, owner_of
    emrandom = declared.addresses(REPO).get("VTABLE", "rng", "emRandom").value("steam")
    seeds = set()
    for cls, c in facts["ctors"].items():
        for e in map(Effect.of, c["writes"]):
            o, off = owner_of(e.loc)
            if o == cls and e.value and str(emrandom) in json.dumps(e.value):
                seeds.add("%s +0x%X" % (short(cls), off + 4))
    return sorted(seeds)


def _extra_part(cov, part, attributable):
    hits = [r for r in cov.rows if r["extra"] == part]
    in_memento = sum(1 for r in hits if r["memento"] != "no")
    ok = attributable and hits and in_memento < len(hits)
    return (Status.REPRODUCED if ok else Status.MISSED,
            "%d words written in the region, %d of them also in a memento%s" %
            (len(hits), in_memento, "" if attributable else " (owner not attributable)"))


def run(cov, facts):
    """[{id, source, claim, status, evidence}]."""
    seeds = _seeds(facts)
    claims = [
        ("lab-control-34", "EMBER_ROLLBACK_INGAME Results", "update control [13] (System +0x54 -> +0x34) is written "
         "and in no save", lambda: _control_word(cov, 0x34, "[13]")),
        ("lab-control-38", "EMBER_ROLLBACK_INGAME Results", "update control [14] (+0x38) is written and in no save",
         lambda: _control_word(cov, 0x38, "[14]")),
        ("lab-control-3C", "EMBER_ROLLBACK_INGAME Results", "update control [15] (+0x3C) is written and in no save",
         lambda: _control_word(cov, 0x3C, "[15]")),
        ("lab-vfx-unlink", "EMBER_ROLLBACK_INGAME Results (OPEN)", "a Vfx object leaves its container's live list "
         "(+0x87C {head, size}) outside the reclaim (slot 14)", lambda: _vfx_unlink(cov)),
        ("lab-decorfx", "EMBER_ROLLBACK_INGAME Results", "DecorFx actors (stage effects) are in no memento",
         lambda: _decorfx(cov)),
    ]
    for word, cid in ((0x1C48, "C1a"), (0x36A4, "C1b"), (0x371C, "C1c")):
        claims.append(("det-" + cid, "EMBER_DETERMINISM C1", "fighter +0x%X is never written by the constructor (a "
                       "heap leftover in the E2 tail)" % word, lambda w=word: _leftover(cov, declared.CHARA, w)))
    claims += [
        ("det-C3-unwritten", "EMBER_DETERMINISM C3", "motion block +0x8D4 (ActionComponent +0xE94) is never written by "
         "the constructor", lambda: _leftover(cov, declared.CHARA_ACTION, MOTION + 0x8D4)),
        ("det-C5", "EMBER_DETERMINISM C5", "fighter memento +0x1D24..+0x1D2C holds garbage at frame 0 and is written by "
         "the first update", lambda: _c5(cov)),
        ("det-C2C3-pointers", "EMBER_DETERMINISM C2/C3", "motion block pointer words (+0x820.., the Action shared_ptr "
         "+0x8B4) are written by the update", lambda: _motion_pointers(cov)),
        ("det-C6", "EMBER_DETERMINISM C6", "the EmRandom seeds embedded in battle objects are the fighters' +0x1C2C, "
         "AI::Detail::Actor +0x214, Decor::RemixComponent +0x2C; none in projectiles",
         lambda: (Status.PARTLY if seeds else Status.MISSED, "constructors storing the EmRandom vftable: " +
                  ", ".join(seeds))),
    ]
    attributable = {e["part"] for e in cov.declared["extras"] if e["owner"].startswith(declared.PREFIX)}
    for part in ("E1", "E2", "E3", "E4", "E5", "E6", "E7", "E8"):
        claims.append(("fr-" + part, "BattleExtras " + part, "%s regions are written by the update and not in a "
                       "memento" % part, lambda p=part: _extra_part(cov, p, p in attributable)))
    claims.append(("fr-E9", "BattleExtras E9", "embedded seeds: written, not in a memento",
                   lambda: (Status.PARTLY if seeds else Status.MISSED, "found by the constructor scan (det-C6); the "
                            "update's draws write a seed through XG::Eva::EmRandom's own methods")))
    out = []
    for cid, source, claim, check in claims:
        status, evidence = check()
        out.append({"id": cid, "source": source, "claim": claim, "status": status, "evidence": evidence})
    return out
