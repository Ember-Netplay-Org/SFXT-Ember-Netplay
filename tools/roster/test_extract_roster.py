"""Tests for extract_roster.py on made-up Lua. Run: python -I tools/roster/test_extract_roster.py"""
import sys
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import extract_roster as er  # noqa: E402


class LuaReaderTests(unittest.TestCase):
    def test_keyed_nested_and_comments(self):
        text = """
        -- a comment
        things = {
            { ['code'] = 'AAA', ['n'] = 3, ['x'] = -1.5, ['t'] = { }, }, --- trailing
            { code = "B\\"B", ['n'] = 0, ['ok'] = true; },
            --[[ block
            comment ]]
        }
        later = 1 / 2   -- never read: reading stops at the table's end
        """
        got = er.global_table(text, "things")
        self.assertEqual(got[0], {"code": "AAA", "n": 3, "x": -1.5, "t": []})
        self.assertEqual(got[1], {"code": 'B"B', "n": 0, "ok": True})

    def test_bare_values_make_a_list(self):
        self.assertEqual(er.global_table("t = {1, 2; 'x'}", "t"), [1, 2, "x"])

    def test_missing_table_and_unclosed_table(self):
        with self.assertRaises(er.LuaError):
            er.global_table("a = {}", "b")
        with self.assertRaises(er.LuaError):
            er.global_table("a = { {", "a")

    def test_arithmetic_inside_the_table_is_refused(self):
        with self.assertRaises(er.LuaError):
            er.global_table("a = { ['x'] = 60 * 3 }", "a")

    def test_repeated_key_and_mixed_entries_are_refused(self):
        with self.assertRaises(er.LuaError):
            er.global_table("a = { x = 1, x = 2 }", "a")
        with self.assertRaises(er.LuaError):
            er.global_table("a = { x = 1, 2 }", "a")

    def test_a_reference_to_the_name_is_not_its_definition(self):
        text = "b = a = {1}\na = {2}"
        self.assertEqual(er.global_table(text, "a"), [1])


def fighter(code, costumes=3):
    return {"code": code, "costume_num": costumes}


def stage(code, floors=1, kind="NORMAL"):
    return {"code": code, "floor_count": floors, "type": kind}


class PickSpaceTests(unittest.TestCase):
    def setUp(self):
        self.saved = (dict(er.NAMES), dict(er.STAGE_NAMES), set(er.GUESTS))
        er.NAMES.clear()
        er.NAMES.update({"AAA": "Alpha", "BBB": "Beta"})
        er.STAGE_NAMES.clear()
        er.STAGE_NAMES.update({"TRN": "Training", "ONE": "First"})
        er.GUESTS.clear()
        er.GUESTS.add("BBB")

    def tearDown(self):
        er.NAMES.clear()
        er.NAMES.update(self.saved[0])
        er.STAGE_NAMES.clear()
        er.STAGE_NAMES.update(self.saved[1])
        er.GUESTS.clear()
        er.GUESTS.update(self.saved[2])

    def test_fighters_take_their_ids_from_the_table_order(self):
        got = er.fighters_of([fighter("BBB", 1), fighter("AAA")])
        self.assertEqual([f["code"] for f in got], ["BBB", "AAA"])
        self.assertEqual([f["id"] for f in got], [0, 1])
        self.assertEqual([f["guest"] for f in got], [True, False])
        self.assertEqual(got[0]["costumes"], 1)

    def test_fighters_refuse_what_they_cannot_name_or_count(self):
        for table in (
            [fighter("AAA"), fighter("AAA")],          # repeated
            [fighter("AAA"), fighter("CCC")],          # no English name
            [fighter("AAA")],                          # BBB missing from the game
            [fighter("AAA", 0), fighter("BBB")],       # no costumes
            [fighter("AAA", 4), fighter("BBB")],       # too many
            [fighter("AA"), fighter("BBB")],           # not three characters
            [],
            {"code": "AAA"},
        ):
            with self.assertRaises(er.LuaError, msg=str(table)):
                er.fighters_of(table)

    def test_stages_keep_their_kind_and_floors(self):
        got = er.stages_of([stage("TRN", kind="TRAINING"), stage("ONE", 2)])
        self.assertEqual([s["kind"] for s in got], ["TRAINING", "NORMAL"])
        self.assertEqual(got[1]["floors"], 2)
        self.assertNotIn("versus", got[0])

    def test_stages_refuse_unknown_kinds_floors_and_names(self):
        for table in (
            [stage("TRN", kind="TRAINING"), stage("ONE", kind="ODD")],
            [stage("TRN", kind="TRAINING"), stage("ONE", 0)],
            [stage("TRN", kind="TRAINING"), stage("ONE"), stage("ONE")],
            [stage("TRN", kind="TRAINING"), stage("ONE"), stage("TWO")],
            [stage("ONE")],
        ):
            with self.assertRaises(er.LuaError, msg=str(table)):
                er.stages_of(table)

    def test_the_space_is_deterministic_and_fingerprinted_by_the_source(self):
        lua = (b"charas = { { ['code'] = 'AAA', ['costume_num'] = 3 }, { ['code'] = 'BBB', ['costume_num'] = 1 } }\n"
               b"fields = { { ['code'] = 'TRN', ['floor_count'] = 1, ['type'] = 'TRAINING' },"
               b" { ['code'] = 'ONE', ['floor_count'] = 2, ['type'] = 'NORMAL' } }\n"
               b"later = 60 * 3\n")
        first, second = er.pick_space(lua), er.pick_space(lua)
        self.assertEqual(er.to_json(first), er.to_json(second))
        self.assertEqual(er.to_inc(first), er.to_inc(second))
        self.assertNotEqual(first["fingerprint"], er.pick_space(lua + b"-- x\n")["fingerprint"])
        self.assertIn('{"AAA", "Alpha", 3, false},', er.to_inc(first))
        self.assertIn('{"ONE", "First", 2, StageKind::Normal},', er.to_inc(first))

    def test_the_data_must_have_every_colour_file_of_every_costume(self):
        import tempfile
        fighters = [{"code": "AAA", "costumes": 2}]
        with tempfile.TemporaryDirectory() as root:
            folder = Path(root) / "resource/CMN/battle/chara/AAA"
            folder.mkdir(parents=True)
            for costume in (1, 2):
                for colour in er.COLOUR_FILES:
                    (folder / f"AAA_{costume:02d}_{colour:02d}.obj.emm").write_bytes(b"")
            er.check_colour_files(root, fighters)
            (folder / "AAA_02_02.obj.emm").unlink()
            with self.assertRaises(er.LuaError):
                er.check_colour_files(root, fighters)


if __name__ == "__main__":
    unittest.main()
