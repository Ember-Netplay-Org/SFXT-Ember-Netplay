"""Tests of check_coverage.py on tiny fake tables, and of the source reader on this repo (no game, no IDA):
python -I tools/coverage/test_check_coverage.py"""
import copy
import os
import sys
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import check_coverage  # noqa: E402
import declared  # noqa: E402

SNAP = {
    "extras": [{"part": "E7", "owner": "Match", "begin": 0x1E4, "end": 0x1E8, "kind": "saved"},
               {"part": "E2", "owner": "Fighter", "begin": 0x1C30, "end": 0x3720, "kind": "saved"},
               {"part": "E2", "owner": "Fighter", "begin": 0x3690, "end": 0x3698, "kind": "live"}],
    "masks": {"Fighter": [{"scope": "Both", "when": "Always", "ranges": [[0x130, 0x1A30]]}]},
    "ring_keys": {"Fighter": 0x3704},
    "data_globals": {"0x1331994": "rng.emRandomSingleton"},
}


def table(missing=(), ranges=None):
    return {"declared": copy.deepcopy(SNAP),
            "ranges": ranges if ranges is not None else [
                {"owner": "Match", "offset": 0x1E4, "size": 4, "extra": "E7", "coverage": "covered"},
                {"owner": "Fighter", "offset": 0x3690, "size": 8, "extra": "E2 live", "coverage": "live (kept by design)"}],
            "missing": list(missing)}


def snap(**changes):
    s = copy.deepcopy(SNAP)
    s.update(changes)
    return s


class CheckTest(unittest.TestCase):
    def test_clean_table_passes(self):
        code, lines = check_coverage.check(table(), snap())
        self.assertEqual(code, 0, lines)

    def test_missing_fails_and_lists_each(self):
        m = [{"owner": "System->+0x54", "offset": 0x34, "size": 12, "writers": ["Update"], "readers": ["Update"]}]
        code, lines = check_coverage.check(table(missing=m), snap())
        self.assertEqual(code, 1)
        self.assertTrue(any("System->+0x54 +0x34..+0x40" in x for x in lines), lines)

    def test_extra_removed_from_code_fails(self):
        code, lines = check_coverage.check(table(), snap(extras=[e for e in SNAP["extras"] if e["part"] != "E7"]))
        self.assertEqual(code, 2)
        self.assertTrue(any("not in the code" in x for x in lines), lines)
        self.assertTrue(any("no longer saves" in x for x in lines), lines)

    def test_extra_added_to_code_fails(self):
        more = SNAP["extras"] + [{"part": "E12", "owner": "System->+0x54", "begin": 0x34, "end": 0x40, "kind": "saved"}]
        code, lines = check_coverage.check(table(), snap(extras=more))
        self.assertEqual(code, 2)
        self.assertTrue(any("in the code, not in the table" in x for x in lines), lines)

    def test_mask_scope_change_fails(self):
        changed = {"Fighter": [{"scope": "PeersOnly", "when": "Always", "ranges": [[0x130, 0x1A30]]}]}
        code, lines = check_coverage.check(table(), snap(masks=changed))
        self.assertEqual(code, 2)
        self.assertTrue(any("masks" in x and "Fighter" in x for x in lines), lines)

    def test_mask_condition_change_fails(self):
        changed = {"Fighter": [{"scope": "Both", "when": "FacesCamera", "ranges": [[0x130, 0x1A30]]}]}
        code, _ = check_coverage.check(table(), snap(masks=changed))
        self.assertEqual(code, 2)

    def test_ring_key_change_fails(self):
        code, lines = check_coverage.check(table(), snap(ring_keys={"Fighter": 0x3708}))
        self.assertEqual(code, 2)
        self.assertTrue(any("ring_keys" in x for x in lines), lines)

    def test_range_outside_its_extra_fails(self):
        r = [{"owner": "Match", "offset": 0x1E0, "size": 8, "extra": "E7", "coverage": "covered"}]
        code, _ = check_coverage.check(table(ranges=r), snap())
        self.assertEqual(code, 2)

    def test_live_words_need_not_lie_in_a_saved_extra(self):
        r = [{"owner": "Fighter", "offset": 0x3690, "size": 8, "extra": "E2 live", "coverage": "live (kept by design)"}]
        code, _ = check_coverage.check(table(ranges=r), snap())
        self.assertEqual(code, 0)

    def test_a_table_without_a_block_is_unreadable(self):
        t = table()
        del t["declared"]
        code, _ = check_coverage.check(t, snap())
        self.assertEqual(code, 3)


class DeclaredTest(unittest.TestCase):
    REPO = os.path.normpath(os.path.join(HERE, "..", ".."))

    def test_the_repo_reads_whole(self):
        s = declared.snapshot(self.REPO)
        self.assertTrue({"E1", "E2", "E3", "E4", "E5", "E6", "E7", "E8", "E10"} <= {e["part"] for e in s["extras"]})
        self.assertEqual(len(s["masks"]), 22)
        self.assertEqual(len(s["ring_keys"]), 22)
        self.assertTrue(all(g["ranges"] for v in s["masks"].values() for g in v))

    def test_net_constants_resolve(self):
        rows = declared.masks(self.REPO)[declared.PROJECTILE]
        camera = [g for g in rows if g["when"] == "FacesCamera"]
        self.assertEqual(camera[0]["ranges"], [(0x6C + 4, 0x9C + 4)])


if __name__ == "__main__":
    unittest.main()
