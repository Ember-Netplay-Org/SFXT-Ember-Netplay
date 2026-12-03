"""Self-tests for checkpoints.py on fake logs: equal, mismatch, missing lines, both line formats, battles, CRLF."""
import os
import subprocess
import sys
import tempfile
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
SCRIPT = os.path.join(HERE, "checkpoints.py")
sys.path.insert(0, HERE)
import checkpoints as cp  # noqa: E402


def check(a_text, b_text, newline="\n"):
    """Runs the checker on two log texts. Returns (exit code, stdout)."""
    with tempfile.TemporaryDirectory() as d:
        paths = []
        for name, text in (("a.log", a_text), ("b.log", b_text)):
            path = os.path.join(d, name)
            with open(path, "w", encoding="utf-8", newline="") as f:
                f.write(text.replace("\n", newline))
            paths.append(path)
        r = subprocess.run([sys.executable, "-I", SCRIPT, *paths], capture_output=True, text=True, timeout=30)
    return r.returncode, r.stdout


class CheckpointTests(unittest.TestCase):
    def test_equal_logs_pass(self):
        log = "boot\ncheckpoint: 10 ab12\ncheckpoint: 11 cd34\n"
        rc, out = check(log, log)
        self.assertEqual(rc, 0, out)
        self.assertIn("total: compared 2, equal 2, only in A 0, only in B 0", out)
        self.assertIn("PASS", out)

    def test_mismatch_names_the_first_frame_and_both_lines(self):
        a = "boot\ncheckpoint: 10 ab12\ncheckpoint: 11 cd34\n"
        b = "boot\ncheckpoint: 10 ab12\ncheckpoint: 11 cd35\n"
        rc, out = check(a, b)
        self.assertEqual(rc, 1)
        self.assertIn("first mismatch: battle 0, frame 11", out)
        self.assertIn("A line 3: checkpoint: 11 cd34", out)
        self.assertIn("B line 3: checkpoint: 11 cd35", out)
        self.assertIn("FAIL", out)

    def test_missing_lines_are_counted_not_failed(self):
        a = "checkpoint: 10 1\ncheckpoint: 11 2\ncheckpoint: 12 3\n"
        b = "checkpoint: 10 1\ncheckpoint: 11 2\n"
        rc, out = check(a, b)
        self.assertEqual(rc, 0, out)
        self.assertIn("total: compared 2, equal 2, only in A 1, only in B 0", out)

    def test_no_common_checkpoint_fails(self):
        rc, out = check("nothing here\n", "checkpoint: 1 2\n")
        self.assertEqual(rc, 1)
        self.assertIn("FAIL: no checkpoint lines in both logs", out)

    def test_old_final_frame_lines_compare_with_checkpoint_lines(self):
        a = "checkpoint: 10 0x00AB12\n"
        b = "net: final frame 10 checksum AB12 (4 rollbacks)\n"
        rc, out = check(a, b)
        self.assertEqual(rc, 0, out)
        self.assertIn("compared 1, equal 1", out)

    def test_old_final_frame_mismatch_fails(self):
        rc, _ = check("net: final frame 10 checksum 2E2AC0EA (4 rollbacks)\n",
                      "net: final frame 10 checksum 2E2AC0EB (4 rollbacks)\n")
        self.assertEqual(rc, 1)

    def test_battles_are_compared_one_by_one(self):
        a = "battle System 0x1\ncheckpoint: 5 aa\nbattle System 0x2\ncheckpoint: 5 bb\n"
        b = "battle System 0x1\ncheckpoint: 5 aa\nbattle System 0x2\ncheckpoint: 5 cc\n"
        rc, out = check(a, b)
        self.assertEqual(rc, 1)
        self.assertIn("battle 1: compared 1, equal 1", out)
        self.assertIn("battle 2: compared 1, equal 0", out)
        self.assertIn("first mismatch: battle 2, frame 5", out)

    def test_error_lines_that_mention_battles_are_not_markers(self):
        log = "input: no contest: battle System 0x9 has no Progress\ncheckpoint: 1 ff\n"
        rc, out = check(log, log)
        self.assertEqual(rc, 0, out)
        self.assertIn("battle 0: compared 1, equal 1", out)
        self.assertNotIn("battle 1:", out)

    def test_e2e_battle_marker_starts_a_battle(self):
        a = "e2e: battle 1 start: members 2\ncheckpoint: 3 1\ne2e: battle 2 start: members 2\ncheckpoint: 3 2\n"
        rc, out = check(a, a)
        self.assertEqual(rc, 0, out)
        self.assertIn("battle 2: compared 1, equal 1", out)

    def test_crlf_logs_parse(self):
        log = "boot\r\ncheckpoint: 10 ab12\r\n"
        rc, out = check(log, log, newline="\r\n")
        self.assertEqual(rc, 0, out)

    def test_bad_usage_and_missing_file_exit_2(self):
        r = subprocess.run([sys.executable, "-I", SCRIPT], capture_output=True, text=True, timeout=30)
        self.assertEqual(r.returncode, 2)
        r = subprocess.run([sys.executable, "-I", SCRIPT, "no-such-a.log", "no-such-b.log"],
                           capture_output=True, text=True, timeout=30)
        self.assertEqual(r.returncode, 2)

    def test_parse_reads_first_line_for_a_frame(self):
        with tempfile.TemporaryDirectory() as d:
            path = os.path.join(d, "x.log")
            with open(path, "w", encoding="utf-8") as f:
                f.write("checkpoint: 7 1\ncheckpoint: 7 2\n")
            battles = cp.parse(path)
        self.assertEqual(battles[0][7].value, 1)
        self.assertEqual(battles[0][7].line, 1)


if __name__ == "__main__":
    unittest.main()
