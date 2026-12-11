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
import reviewed  # noqa: E402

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

    def test_action_holders_read_from_the_source(self):
        with open(os.path.join(self.REPO, "src", "game", "battle", "HashMasks.cxx"), encoding="utf-8") as f:
            holders = declared._action_holders(f.read())
        # Each holder's entries, then its category lists 16 bytes apart: 6 attack lists, 12 hit lists, 1 body list.
        attack = [0x174] + [0x174 + 0x98 + 0x10 * i for i in range(6)]
        hit = [0x174 + 0x20C] + [0x174 + 0x20C + 0x94 + 0x10 * i for i in range(12)]
        body = [0x174 + 0x364, 0x174 + 0x364 + 0x10]
        self.assertEqual([v.offset for v in holders(0x174)], attack + hit + body)


class ConstantsTest(unittest.TestCase):
    """declared.Constants: the one reader of the code's numbers."""

    SOURCE = """
        // a comment with constexpr int kNot = 1;
        constexpr std::size_t kBegin = 0x5C0, kEnd = 0xEB0, kAction = kBegin + 0x8B4, kSize = 8;
        constexpr Range kTeam = {0x40, 0x80};
        constexpr Range kParts[] = {{0x74, 0x84}, {0x90, 0xA4}};
        constexpr std::size_t kAt[] = {0x54, 0x5C};
        constexpr Part kKinds[] = {{{0xB0, 0xE0}, RegionKind::Camera}, {{0xE0, 0x100}, RegionKind::CameraAim}};
        constexpr std::array<std::size_t, 3> kWords = {kBegin, kEnd << 1, 0x9C | 1};
        constexpr std::uint32_t kStep = 0x9E3779B9u;
        constexpr const char kName[] = "UniqueControlComponent@";
        constexpr bool InRange(std::size_t offset, std::size_t size = 4) { return offset < kEnd; }
        constexpr int kCast = static_cast<int>(kBegin);
    """

    def test_every_form_the_code_uses(self):
        c = declared.Constants(self.SOURCE)
        self.assertEqual(c["kAction"], 0x5C0 + 0x8B4)
        self.assertEqual(c["kSize"], 8)
        self.assertEqual(c.range("kTeam"), (0x40, 0x80))
        self.assertEqual(c["kParts"], [[0x74, 0x84], [0x90, 0xA4]])
        self.assertEqual(c["kAt"], [0x54, 0x5C])
        self.assertEqual(c["kKinds"], [[[0xB0, 0xE0], "Camera"], [[0xE0, 0x100], "CameraAim"]])
        self.assertEqual(c["kWords"], [0x5C0, 0xEB0 << 1, 0x9D])
        self.assertEqual(c["kStep"], 0x9E3779B9)
        self.assertEqual(c["kName"], "UniqueControlComponent@")
        self.assertNotIn("kNot", c.values)
        self.assertNotIn("InRange", c.values)

    def test_what_it_cannot_evaluate_is_an_error_when_asked(self):
        c = declared.Constants(self.SOURCE)
        with self.assertRaisesRegex(ValueError, "kCast"):
            c["kCast"]
        with self.assertRaisesRegex(ValueError, "kAbsent not found"):
            c["kAbsent"]

    def test_a_family_owner_names_every_member(self):
        family = declared._class_family("UniqueControlComponent@", "@Detail@Chara@Battle@SFTK@XG@@")
        self.assertEqual(family, "XG::SFTK::Battle::Chara::Detail::*UniqueControlComponent")
        self.assertTrue(declared.owns(family, "XG::SFTK::Battle::Chara::Detail::UniqueControlComponent"))
        self.assertTrue(declared.owns(family, "XG::SFTK::Battle::Chara::Detail::GUL::UniqueControlComponent"))
        self.assertFalse(declared.owns(family, "XG::SFTK::Battle::Chara::Detail::StatusComponent"))

    def test_the_repo_declares_e6_e12_e13_and_the_visual_words(self):
        parts = {(e["part"], e["owner"], e["begin"], e["end"]) for e in declared.extras(DeclaredTest.REPO)}
        self.assertIn(("E6", declared.SYSTEM + "->+0x54", 0x10, 0x40), parts)
        self.assertIn(("E12", declared.PREFIX + "Camera::Detail::Actor->+0x54", 0x10, 0xE0), parts)
        self.assertIn(("E12", declared.PREFIX + "Camera::Detail::Actor->+0x64", 0x10, 0xE0), parts)
        self.assertIn(("E12", declared.PREFIX + "Camera::Detail::Actor", 0xE0, 0x100), parts)  # the motion's aim
        self.assertIn(("E13", declared.PREFIX + "Chara::Detail::*UniqueControlComponent", 0x6C, 0x70), parts)
        self.assertIn(("visual words", declared.VFX_VISUAL, 0xBC, 0xC0), parts)


class ReviewedTest(unittest.TestCase):
    def test_a_reviewed_range_has_its_verdict_and_reason(self):
        v, reason = reviewed.verdict(declared.INPUT_DETAIL, 0x200D4)
        self.assertEqual(v, reviewed.NOT_IN_NETPLAY)
        self.assertTrue(reason)
        self.assertIsNone(reviewed.verdict(declared.INPUT_DETAIL, 0x20200))
        self.assertIsNone(reviewed.verdict(declared.CHARA, 0x60))

    def test_the_holders_limit_words_are_saved_by_the_games_memento(self):
        holder = declared.PREFIX + "Action::AttackHolder"
        self.assertIsNotNone(reviewed.saved_static(holder, 0x14))
        self.assertIsNotNone(reviewed.saved_static(holder, 0x98))
        self.assertIsNone(reviewed.saved_static(holder, 0xA0))
        self.assertIsNotNone(reviewed.saved_static(declared.PREFIX + "Action::HitHolder", 0x14))
        self.assertIsNone(reviewed.verdict(holder, 0x14))


if __name__ == "__main__":
    unittest.main()
