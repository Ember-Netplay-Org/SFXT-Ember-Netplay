"""Self-test of desyncpair.py on fake reports: a Bugsink event and a spool file of one checkpoint, as the game writes them
(src/ember/SfxtDesyncReport.cxx, BytesDetail; the lines of src/battle/DumpLines.hxx; the spool file of the library's
platform/DesyncReport.cxx, SpoolJson)."""
import io
import json
import pathlib
import sys
import tempfile
import unittest

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parent))
import desyncpair  # noqa: E402

MATCH = "0000000000000001-0-1.1.1"
TITLE = f"SFxT desync: build 7e849ca24f41 match {MATCH}"
TEST_TITLE = f"SFxT desync (test): build 7e849ca24f41 match {MATCH}"


def detail(checkpoint, lines, note=None):
    text = ("Part sums at checkpoint 30, here and at the other copy:\n"
            "36befb87 cb04baad E2 fighter tail (differs)\n"
            "\nHashed bytes of the parts that differ at checkpoint 30, this copy's (tools/desyncpair.py pairs them with the"
            " other player's report):\n"
            f"# sfxt state dump: frame {checkpoint}, peers\n" + "".join(line + "\n" for line in lines))
    return text + (note + "\n" if note else "")


class DesyncPairTest(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.dir = pathlib.Path(self.tmp.name)

    def tearDown(self):
        self.tmp.cleanup()

    def event(self, name, lines, title=TITLE, checkpoint=30, note=None):
        """A Bugsink event as saved: the report's log (ReportLog: comment, detail, then the log's tail) under extra.logs."""
        path = self.dir / name
        log = (f"{title}\nThis copy: P1\n\n" + detail(checkpoint, lines, note) +
               "\nThe last lines of sfxt.log before the desync (redacted):\nE2 fighter tail #9 +0x0 ffff\n")
        path.write_text(json.dumps({"extra": {"comment": title, "logs": {"sfxt.log": log}}}), encoding="utf-8")
        return path

    def spool(self, name, lines, title=TITLE, note=None):
        """The file the game spools for the launcher: the log's tail apart, in log_tail."""
        path = self.dir / name
        path.write_text(json.dumps({"schema": 2, "time": 0, "app_version": "1.0.0-beta.21", "build_id": "7e84",
                                    "source_revision": "x", "watcher": False, "comment": f"{title}\nThis copy: P2",
                                    "detail": detail(30, lines, note), "log_tail": "E2 fighter tail #9 +0x0 ffff\n"}),
                        encoding="utf-8")
        return path

    def run_pair(self, a, b):
        out = io.StringIO()
        code = desyncpair.main([str(a), str(b)], out)
        return code, out.getvalue()

    def test_the_differing_word_is_named_at_its_offset(self):
        # A forced desync's report (a test's title) pairs with the other copy's field report of the same match.
        a = self.event("a.json", ["E2 fighter tail #0 +0x0 00112233", "E2 fighter tail #1 +0x1C40 01000000aa"], title=TEST_TITLE)
        b = self.spool("b.json", ["E2 fighter tail #0 +0x0 00112233", "E2 fighter tail #1 +0x1C40 02000000aa"])
        code, out = self.run_pair(a, b)
        self.assertEqual(code, 1, out)
        self.assertIn("checkpoint 30: 2 entries, 1 differ", out)
        self.assertIn("E2 fighter tail #1: +0x1C40..+0x1C41: 01/02", out)
        self.assertNotIn("#0:", out)
        # The log tail's line after the dump is not read as bytes.
        self.assertNotIn("#9", out)

    def test_equal_bytes_and_an_entry_only_one_side_has(self):
        same = ["E2 fighter tail #0 +0x0 00112233"]
        code, out = self.run_pair(self.event("a.json", same), self.spool("b.json", same))
        self.assertEqual(code, 0, out)
        code, out = self.run_pair(self.event("a.json", same), self.spool("b.json", same + ["E8 voice #0 +0x4 01"]))
        self.assertEqual(code, 1, out)
        self.assertIn("E8 voice #0: only in B", out)
        # A projectile only one copy has: the other's report holds the heading and no line of it.
        code, out = self.run_pair(self.event("a.json", ["Projectile::Detail::Actor #0 +0x0 0102"]), self.spool("b.json", []))
        self.assertEqual(code, 1, out)
        self.assertIn("Projectile::Detail::Actor #0: only in A", out)

    def test_what_a_report_left_out_is_shown(self):
        note = "(1 part left out, past the report's room)"
        code, out = self.run_pair(self.event("a.json", ["E2 fighter tail #0 +0x0 00"], note=note),
                                  self.spool("b.json", ["E2 fighter tail #0 +0x0 00", "E2 fighter tail #1 +0x0 00"]))
        self.assertEqual(code, 1, out)
        self.assertIn(f"A says {note}", out)
        self.assertIn("E2 fighter tail #1: only in B", out)

    def test_reports_that_do_not_pair(self):
        lines = ["E2 fighter tail #0 +0x0 00"]
        other = self.spool("b.json", lines, title="SFxT desync: build 7e849ca24f41 match 0000000000000001-0-2.1.1")
        code, out = self.run_pair(self.event("a.json", lines), other)
        self.assertEqual(code, 3, out)
        self.assertIn("not one match", out)
        code, out = self.run_pair(self.event("a.json", lines), self.event("c.json", lines, checkpoint=60))
        self.assertEqual(code, 3, out)
        self.assertIn("not one checkpoint", out)
        gone = self.dir / "gone.txt"
        gone.write_text(f"{TITLE}\n\nHashed bytes of the parts that differ: not kept; checkpoint 30's save was gone here\n",
                        encoding="utf-8")
        code, out = self.run_pair(gone, self.spool("b.json", lines))
        self.assertEqual(code, 3, out)
        self.assertIn("A carries no hashed bytes", out)
        untitled = self.dir / "untitled.txt"
        untitled.write_text(detail(30, lines), encoding="utf-8")
        code, out = self.run_pair(untitled, untitled)
        self.assertEqual(code, 3, out)
        self.assertIn("A is no SFxT desync report", out)
        # Both reports left every differing part out: nothing compared is not "the bytes agree".
        note = "(1 part left out, past the report's room)"
        code, out = self.run_pair(self.event("a.json", [], note=note), self.spool("b.json", [], note=note))
        self.assertEqual(code, 3, out)
        self.assertIn("neither report kept a line", out)
        self.assertEqual(desyncpair.main([str(self.dir / "missing.json"), str(untitled)], io.StringIO()), 2)


if __name__ == "__main__":
    unittest.main()
