"""The generated part of docs/design/EMBER_STATE_COVERAGE.md: tables (a)-(f) and the cross-check, from a built
coverage (coverage_table.build) and the cross-check (crosscheck.run). Python stdlib only."""
from collections import Counter, defaultdict

from coverage_table import GlobalVerdict, Verdict, hexr, short

# The verdicts listed row by row in (a); the others are counted per class (every row is in state_coverage.json).
SHOWN = (Verdict.MISSING, Verdict.UNKNOWN, Verdict.LIVE)


def _cell(xs, n=2):
    xs = list(xs)
    return ", ".join(x.replace("XG::SFTK::Battle::", "") for x in xs[:n]) + (" +%d" % (len(xs) - n) if len(xs) > n else "")


def per_class(rng):
    by = defaultdict(list)
    for r in rng:
        by[r["owner"]].append(r)
    out = ["### (a) Per class", "",
           "One block per owner the update writes (a class by its RTTI name, or `Class->+0xNN`, the object a pointer field "
           "of that class points at, when the alias table names it). Covered ranges are counted, not listed; every "
           "MISSING, unknown and live range is a row (the rest are counted; state_coverage.json has every row). "
           "Columns: offset range | written by | in memento (yes = record and restore, record / restore = "
           "only that side seen) | in an extra | hashed (L+P both scopes, L only, no, owner entry = inside the owner's "
           "ring entry, - not saved) | verdict | gameplay readers in the update.", ""]
    pointees = Counter()
    for owner in sorted(by, key=lambda o: (o.count("->"), short(o))):
        rows = by[owner]
        if all(r["verdict"] in Verdict.COUNTED_ONLY for r in rows):
            pointees[owner.split("->")[0]] += sum(r["end"] - r["begin"] for r in rows) // 4
            continue
        cov = [r for r in rows if r["verdict"] == Verdict.COVERED]
        rest = [r for r in rows if r["verdict"] in SHOWN]
        words = Counter()
        for r in rows:
            words[r["verdict"]] += (r["end"] - r["begin"]) // 4
        out.append("**%s**: %s" % (short(owner), ", ".join("%s %d" % (v, words[v]) for v in Verdict.ORDER if words[v])))
        if cov:
            out.append("covered words: %d in %d ranges (%s)" % (
                sum((r["end"] - r["begin"]) // 4 for r in cov), len(cov),
                ", ".join(sorted({("E" if r["extra"] else "memento") + (" " + r["extra"] if r["extra"] else "")
                                  for r in cov}))))
        if rest:
            out.append("")
            out.append("| offset | written by | memento | extra | hashed | verdict | readers |")
            out.append("|---|---|---|---|---|---|---|")
            for r in rest[:60]:
                out.append("| %s | %s | %s | %s | %s | %s | %s |" % (
                    hexr(r["begin"], r["end"]), _cell(r["writers"]), r["memento"], r["extra"] or "", r["hashed"],
                    r["verdict"], _cell(r["readers"])))
            if len(rest) > 60:
                out.append("| ... | %d more rows in state_coverage.json | | | | | |" % (len(rest) - 60))
        out.append("")
    out.append("Pointees of unknown class (words written through a pointer field the alias table does not name; "
               "mostly std containers, shared_ptr control blocks and component tables), by the class holding the "
               "pointer: " + ", ".join("%s %d" % (short(k), v) for k, v in pointees.most_common()) + ".")
    out.append("")
    return out


def globals_section(glob):
    counts = Counter(g["verdict"].split(":")[0] for g in glob)
    out = ["### (b) Globals the update writes", "",
           "Every write the update makes to an address in .data/.bss (directly, or through a callee that was handed "
           "the address): %d words. Counts: %s. Rows: the globals read by another function (all are in "
           "state_coverage.json)." % (len(glob), ", ".join("%s %d" % kv for kv in counts.most_common())), "",
           "| global | written by | read by (others) |", "|---|---|---|"]
    for g in glob:
        if g["verdict"] == GlobalVerdict.SHARED:
            out.append("| 0x%X | %s | %s |" % (g["ea"], _cell(g["writers"]), _cell(g["readers"])))
    out.append("")
    return out


def missing_section(missing):
    out = ["### (c) MISSING, ranked", "",
           "Written by the update, in no memento and no extra, in a gameplay class, and read back by gameplay code in the "
           "update. Ranked by the owner's gameplay weight, then the number of readers.", "",
           "`x` marks a range every writer of which is a method of another class (context mixing: most likely that "
           "class's object, listed last).", "",
           "| # | owner | range | written by | read by | x |", "|---|---|---|---|---|---|"]
    for i, r in enumerate(missing, 1):
        out.append("| %d | %s | %s | %s | %s | %s |" % (i, short(r["owner"]), hexr(r["begin"], r["end"]),
                                                       _cell(r["writers"], 3), _cell(r["readers"], 4),
                                                       "x" if r.get("cross_class") else ""))
    out.append("")
    return out


def leftovers_section(left):
    out = ["### (d) Heap leftovers", "",
           "Per constructed class: words inside a saved range (memento-recorded or an extra) that its constructor "
           "tree never writes. `upd` marks words the update writes (garbage only until the first update: C5's kind); "
           "the rest are never written by the constructor or the update (C1's kind: padding, allocator words, or "
           "fields a setup method writes).", "",
           "| class | size | saved words | ctor words | never written by the constructor |", "|---|---|---|---|---|"]
    for x in left:
        runs = ", ".join(hexr(b, e) + (" upd" if u else "") for b, e, u in x["left"][:24])
        if len(x["left"]) > 24:
            runs += " ... (%d runs)" % len(x["left"])
        out.append("| %s | %s | %d | %d | %s |" % (short(x["class"]), "0x%X" % x["size"] if x["size"] else "?",
                                                   x["saved_words"], x["ctor_words"], runs))
    out.append("")
    return out


def pointers_section(ptrs):
    out = ["### (e) Pointer-valued words inside saved ranges", "",
           "Words the update writes with a pointer value (heap: an object or buffer address; image: a vftable or "
           "static) inside a memento or an extra, with their hash status.", "",
           "| owner | range | pointer | memento | extra | hashed | written by |", "|---|---|---|---|---|---|---|"]
    for r in ptrs:
        out.append("| %s | %s | %s | %s | %s | %s | %s |" % (short(r["owner"]), hexr(r["begin"], r["end"]), r["ptr"],
                                                              r["memento"], r["extra"] or "", r["hashed"],
                                                              _cell(r["writers"])))
    out.append("")
    return out


def known_section(known):
    c = Counter(k["status"] for k in known)
    out = ["### Cross-check against the lab and determinism logs", "",
           "%d checks: %s." % (len(known), ", ".join("%s %d" % kv for kv in c.most_common())), "",
           "| id | source | claim | status | evidence |", "|---|---|---|---|---|"]
    for k in known:
        out.append("| %s | %s | %s | %s | %s |" % (k["id"], k["source"], k["claim"], k["status"],
                                                   k["evidence"].replace("|", "/")))
    out.append("")
    return out


def markdown(cov, known):
    lines = ["<!-- generated by tools/coverage/coverage_table.py --md; do not edit by hand -->", ""]
    lines += per_class(cov.ranges)
    lines += globals_section(cov.globals)
    lines += missing_section(cov.missing)
    lines += leftovers_section(cov.leftovers)
    lines += pointers_section(cov.pointer_words())
    lines += known_section(known)
    return "\n".join(lines) + "\n"
