"""Tests of check_coverage.py on tiny fake tables (no game, no IDA): python -I tools/coverage/test_check_coverage.py"""
import os
import sys
import unittest

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import check_coverage  # noqa: E402

EXTRAS = [{"part": "E7", "owner": "Match", "begin": 0x1E4, "end": 0x1E8, "kind": "saved"},
          {"part": "E2", "owner": "Fighter", "begin": 0x1C30, "end": 0x3720, "kind": "saved"},
          {"part": "E2", "owner": "Fighter", "begin": 0x3690, "end": 0x3698, "kind": "live"}]
MASKS = {"Fighter": [{"scope": "Both", "ranges": [(0x130, 0x1A30)]}]}


def table(missing=(), ranges=None, extras=EXTRAS, masks=MASKS):
    return {"declared": {"extras": [dict(e) for e in extras],
                         "masks": {k: [{"scope": g["scope"], "ranges": [list(r) for r in g["ranges"]]} for g in v]
                                   for k, v in masks.items()}},
            "ranges": ranges if ranges is not None else [
                {"owner": "Match", "offset": 0x1E4, "size": 4, "extra": "E7", "coverage": "covered"},
                {"owner": "Fighter", "offset": 0x3690, "size": 8, "extra": "E2 live", "coverage": "live (kept by design)"}],
            "missing": list(missing)}


class CheckTest(unittest.TestCase):
    def test_clean_table_passes(self):
        code, lines = check_coverage.check(table(), EXTRAS, MASKS)
        self.assertEqual(code, 0, lines)

    def test_missing_fails_and_lists_each(self):
        m = [{"owner": "System->+0x54", "offset": 0x34, "size": 12, "writers": ["Update"], "readers": ["Update"]}]
        code, lines = check_coverage.check(table(missing=m), EXTRAS, MASKS)
        self.assertEqual(code, 1)
        self.assertTrue(any("System->+0x54 +0x34..+0x40" in x for x in lines), lines)

    def test_extra_removed_from_code_fails(self):
        code, lines = check_coverage.check(table(), [e for e in EXTRAS if e["part"] != "E7"], MASKS)
        self.assertEqual(code, 2)
        self.assertTrue(any("not in the code" in x for x in lines), lines)
        self.assertTrue(any("no longer saves" in x for x in lines), lines)

    def test_extra_added_to_code_fails(self):
        more = EXTRAS + [{"part": "E12", "owner": "System->+0x54", "begin": 0x34, "end": 0x40, "kind": "saved"}]
        code, lines = check_coverage.check(table(), more, MASKS)
        self.assertEqual(code, 2)
        self.assertTrue(any("in the code, not in the table" in x for x in lines), lines)

    def test_mask_change_fails(self):
        code, lines = check_coverage.check(table(), EXTRAS, {"Fighter": [{"scope": "PeersOnly", "ranges": [(0x130, 0x1A30)]}]})
        self.assertEqual(code, 2)
        self.assertTrue(any("Fighter" in x for x in lines), lines)

    def test_range_outside_its_extra_fails(self):
        r = [{"owner": "Match", "offset": 0x1E0, "size": 8, "extra": "E7", "coverage": "covered"}]
        code, lines = check_coverage.check(table(ranges=r), EXTRAS, MASKS)
        self.assertEqual(code, 2)

    def test_live_words_are_not_required_inside_a_saved_extra(self):
        r = [{"owner": "Fighter", "offset": 0x3690, "size": 8, "extra": "E2 live", "coverage": "live (kept by design)"}]
        code, _ = check_coverage.check(table(ranges=r), EXTRAS, MASKS)
        self.assertEqual(code, 0)


class DeclaredTest(unittest.TestCase):
    def test_the_repo_parses(self):
        import declared
        repo = os.path.normpath(os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", ".."))
        parts = {e["part"] for e in declared.extras(repo)}
        self.assertTrue({"E1", "E2", "E3", "E4", "E5", "E6", "E7", "E8", "E10"} <= parts, parts)
        masks = declared.masks(repo)
        self.assertEqual(len(masks), 22)
        self.assertTrue(all(g["ranges"] is not None for v in masks.values() for g in v
                            if g["ranges_name"] != "kProjectileCameraRows"))


if __name__ == "__main__":
    unittest.main()
