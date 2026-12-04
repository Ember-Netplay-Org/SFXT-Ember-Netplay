"""Self-tests for sfxtlog.py: each line kind's record, the variants the tools read, and lines that are not a kind."""
import os
import sys
import tempfile
import unittest

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import sfxtlog as log  # noqa: E402


class LineTests(unittest.TestCase):
    def test_checkpoint_and_final_frame_lines_are_one_kind(self):
        self.assertEqual(log.parse("checkpoint: 10 00000000000000ab"), log.Checkpoint(10, 0xAB))
        self.assertEqual(log.parse("net: final frame 10 checksum 0x00AB (4 rollbacks)"), log.Checkpoint(10, 0xAB))
        self.assertIsNone(log.parse("checkpoint: 10 ab12x"))

    def test_battle_markers_start_the_line_after_an_optional_stamp(self):
        self.assertEqual(log.parse("battle System 0x1: netplay, seed 1"), log.BattleStart())
        self.assertEqual(log.parse("[12:00:01] e2e: battle 3 start: members 2"), log.BattleStart())
        self.assertIsNone(log.parse("input: no contest: battle System 0x9 has no Progress"))

    def test_rollback_lines_of_both_probe_versions(self):
        new = log.parse("rollback: present 7: shown 12 -> loaded -1, replayed 13 to 13, shown after 12; correction")
        self.assertEqual((new.present, new.shown, new.loaded, new.replayed_to), (7, 12, -1, 13))
        self.assertTrue(new.detail.startswith("shown 12 -> loaded -1, replayed 13 to 13"))
        old = log.parse("rollback: present 7: shown 12 -> loaded 10, replayed 3 (mid), shown after 12")
        self.assertEqual((old.loaded, old.replayed_to), (10, None))

    def test_present_note_takes_the_last_present_named(self):
        note = log.parse("present: shown mid-replay: present 9 shows frame 4, the replay is to reach 6")
        self.assertEqual(note, log.PresentNote(9, "shown mid-replay: present 9 shows frame 4, the replay is to reach 6"))
        self.assertEqual(log.parse("present: frame 4 shown again at present 11").present, 11)
        self.assertIsNone(log.parse("present: probe on for session 1, this copy P1"))

    def test_hitch_reads_the_frame_times_line_only(self):
        self.assertEqual(log.parse("hitch: frame 40: work 21.5 ms").frame, 40)
        self.assertIsNone(log.parse("hitch: frame 40 22.10 ms (a b)"))

    def test_coverage_lines(self):
        self.assertEqual(log.parse("coverage: frame -2: flow FloorChangeDemo"), log.CoverageEvent(-2, "flow FloorChangeDemo"))
        counts = log.parse("coverage: battle 1: flow FloorChangeDemo 2, RoundResult 3")
        self.assertTrue(counts.summary)
        self.assertEqual(counts.flows, {"FloorChangeDemo": 2})
        self.assertFalse(log.parse("coverage: battle 1: match tallies fighter 0: nothing (command gem bits 0)").summary)

    def test_sound_lines(self):
        self.assertEqual(log.parse("sound: real 0000beef follows stub 0000abcd of frame 5 (cat 1 a -1 b 2), started at x 5"),
                         log.SoundFollow(0xBEEF, 0xABCD, 5, 1, -1, 2))
        self.assertEqual(log.parse("sound: play stub-resim actor 0x1 cat 2 a 0 b 7 cue 3 e -1 -> 0000abcd frame 9"),
                         log.SoundPlay(2, 0, 7, 0xABCD, 9))
        self.assertEqual(log.parse("sound: stop stub actor 0x1 handle 0000abcd frame 12"), log.SoundStop(0xABCD, 12))
        self.assertEqual(log.parse("sound: battle: 12 stub plays (replays included), 0 pushed out, 9 real starts (at most 2 "
                                   "in one frame), 8 real stops, 1 taken back by a rollback; 3 callbacks"),
                         log.SoundTally())
        self.assertEqual(log.parse("netplay: battle over: 600 frames"), log.NetplayBattleOver())

    def test_match_lines(self):
        self.assertEqual(log.parse("game: result final at frame 510 (confirmed input 512): winner side 1, rounds 2-1"),
                         log.GameResult(510, 1, (2, 1)))
        self.assertEqual(log.parse("match: forcing picks RYU,GUL, stage MSR, all human"), log.MatchForced("RYU,GUL", "MSR"))
        self.assertEqual(log.parse("match: developer launch RYU,GUL on MSR/0 (all floors), 3 round(s)"),
                         log.DeveloperLaunch("RYU,GUL", "MSR/0", True))
        self.assertFalse(log.parse("match: developer launch RYU,GUL on ELV/1, 3 round(s)").all_floors)
        self.assertEqual(log.parse("match: request filled from the launch (RYU)"), log.RequestFilled())

    def test_read_numbers_lines_and_keeps_only_the_kinds_asked_for(self):
        with tempfile.TemporaryDirectory() as d:
            path = os.path.join(d, "sfxt.log")
            with open(path, "w", encoding="utf-8", newline="") as f:
                f.write("boot\r\ncheckpoint: 1 a\r\nhitch: frame 2: x\r\n")
            lines = list(log.read(path, log.Checkpoint))
        self.assertEqual(lines, [log.Line(2, "checkpoint: 1 a", log.Checkpoint(1, 0xA))])

    def test_read_dump(self):
        with tempfile.TemporaryDirectory() as d:
            path = os.path.join(d, "ref-1-5-local.txt")
            with open(path, "w", encoding="utf-8") as f:
                f.write("# header\nE12 camera #1 +0x1C 0a0b\n")
            self.assertEqual(list(log.read_dump(path)), [log.DumpLine("E12 camera", 1, 0x1C, b"\x0a\x0b")])


if __name__ == "__main__":
    unittest.main()
