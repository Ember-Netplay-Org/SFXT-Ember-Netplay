"""Self-test of refdiff.py on fake frame records and state dumps (the lines tests/lab/frame_record_test.cxx pins)."""
import io
import pathlib
import sys
import tempfile
import unittest

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parent))
import refdiff  # noqa: E402

HEADER = "# sfxt frame record 1: battle 1, synctest depth 0, bot supers seed 3, battle seed 5eed0000\n"


def frame(n, peers=0xAA, local=0xBB, pads="0000,0000", stream=0x5EED0000, clock=0, ignored=1, vfx=(1, 0, 0x10), extra=""):
    pads = "-" if n == 0 else pads
    return (f"f {n} {ignored} {pads} {stream:08x} {clock} {local:016x} {peers:016x}\n"
            f"p {n} L Chara::Detail::Actor=4/0/{local:016x} Vfx::Impl::Actor={vfx[0]}/{vfx[1]}/{vfx[2]:016x}{extra}\n"
            f"p {n} P Chara::Detail::Actor=4/0/{peers:016x} E1_input_window=1/0/0000000000000001\n")


def entries(n, scope, hashes):
    return f"e {n} {scope} " + " ".join(f"Vfx::Impl::Actor#{i}={h:016x}" for i, h in enumerate(hashes)) + "\n"


class RefDiffTest(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.dir = pathlib.Path(self.tmp.name)

    def tearDown(self):
        self.tmp.cleanup()

    def write(self, name, text):
        path = self.dir / name
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_text(text, encoding="utf-8")
        return path

    def run_diff(self, *args):
        out = io.StringIO()
        code = refdiff.main([str(a) for a in args], out)
        return code, out.getvalue()

    def test_equal_records_pass(self):
        text = HEADER + "".join(frame(n) for n in range(5))
        code, out = self.run_diff(self.write("a/frames-1.txt", text), self.write("b/frames-1.txt", text))
        self.assertEqual(code, 0, out)
        self.assertIn("RESULT EQUAL: 5 frames compared", out)

    def test_local_only_difference_is_reported_not_judged(self):
        a = HEADER + "".join(frame(n) for n in range(3))
        b = HEADER + "".join(frame(n, local=0xCC) for n in range(3))
        code, out = self.run_diff(self.write("a/frames-1.txt", a), self.write("b/frames-1.txt", b))
        self.assertEqual(code, 0, out)
        self.assertIn("local:   first difference at frame 0 (3 frames differ)", out)
        code, out = self.run_diff(self.dir / "a/frames-1.txt", self.dir / "b/frames-1.txt", "--local")
        self.assertEqual(code, 1, out)

    def test_first_peers_difference_names_the_part(self):
        a = HEADER + "".join(frame(n) for n in range(6))
        b = HEADER + "".join(frame(n, peers=0xAA if n < 4 else 0xAB) for n in range(6))
        code, out = self.run_diff(self.write("a/frames-1.txt", a), self.write("b/frames-1.txt", b))
        self.assertEqual(code, 1, out)
        self.assertIn("peers:   first difference at frame 4 (2 frames differ)", out)
        self.assertIn("Chara::Detail::Actor: A 4/0/00000000000000aa  B 4/0/00000000000000ab", out)
        self.assertIn("Chara::Detail::Actor: first 4, 2 frames", out)
        self.assertIn("RESULT DIFFERENT: battle 1, first at frame 4", out)

    def test_stream_difference_fails_even_with_equal_hashes(self):
        a = HEADER + "".join(frame(n) for n in range(3))
        b = HEADER + "".join(frame(n, stream=0x5EED0000 + (n == 2)) for n in range(3))
        code, out = self.run_diff(self.write("a/frames-1.txt", a), self.write("b/frames-1.txt", b))
        self.assertEqual(code, 1, out)
        self.assertIn("stream:  first difference at frame 2", out)

    def test_different_inputs_are_not_comparable(self):
        a = HEADER + "".join(frame(n) for n in range(3))
        b = HEADER + "".join(frame(n, pads="0040,0000" if n == 2 else "0000,0000") for n in range(3))
        code, out = self.run_diff(self.write("a/frames-1.txt", a), self.write("b/frames-1.txt", b))
        self.assertEqual(code, 3, out)
        self.assertIn("RESULT NOT COMPARABLE: the inputs differ (battle 1 frame 2)", out)

    def test_records_of_different_length_compare_their_common_frames(self):
        a = HEADER + "".join(frame(n) for n in range(10))
        b = HEADER + "".join(frame(n) for n in range(7))
        code, out = self.run_diff(self.write("a/frames-1.txt", a), self.write("b/frames-1.txt", b))
        self.assertEqual(code, 0, out)
        self.assertIn("battle 1: 7 frames compared (A 10, B 7)", out)

    def test_folders_pair_battles_by_number(self):
        self.write("a/frames-1.txt", HEADER + frame(0))
        self.write("a/frames-2.txt", HEADER + frame(0))
        self.write("b/frames-1.txt", HEADER + frame(0))
        self.write("b/frames-2.txt", HEADER + frame(0, peers=1))
        code, out = self.run_diff(self.dir / "a", self.dir / "b")
        self.assertEqual(code, 1, out)
        self.assertIn("RESULT DIFFERENT: battle 2, first at frame 0", out)

    def test_two_files_compare_whatever_their_battles(self):
        code, out = self.run_diff(self.write("a/frames-2.txt", HEADER + frame(0)), self.write("b/frames-1.txt", HEADER + frame(0)))
        self.assertEqual(code, 0, out)
        self.assertIn("battle 2: 1 frames compared", out)

    def test_entries_tell_order_from_state(self):
        a = HEADER + frame(0, local=1, vfx=(2, 0, 3)) + entries(0, "L", [1, 2])
        b = HEADER + frame(0, local=2, vfx=(2, 0, 3)) + entries(0, "L", [2, 1])
        # The class sums are equal (order-free): only the Chara part's local sum differs.
        code, out = self.run_diff(self.write("a/frames-1.txt", a), self.write("b/frames-1.txt", b))
        self.assertEqual(code, 0, out)
        c = HEADER + frame(0, local=1, vfx=(2, 0, 3)) + entries(0, "L", [1, 2])
        d = HEADER + frame(0, local=2, vfx=(2, 0, 4)) + entries(0, "L", [2, 1])
        self.write("c/frames-1.txt", c)
        self.write("d/frames-1.txt", d)
        _, out = self.run_diff(self.dir / "c", self.dir / "d")
        self.assertIn("Vfx::Impl::Actor: entries 2/2, the same hashes in another order", out)
        e = HEADER + frame(0, local=1, vfx=(2, 0, 3)) + entries(0, "L", [1, 2])
        f = HEADER + frame(0, local=2, vfx=(2, 0, 9)) + entries(0, "L", [1, 7])
        self.write("e/frames-1.txt", e)
        self.write("f/frames-1.txt", f)
        _, out = self.run_diff(self.dir / "e", self.dir / "f")
        self.assertIn("Vfx::Impl::Actor: entries 2/2, differing ordinals [1], 1 hashes only in A, 1 only in B", out)

    def test_dumps_name_byte_runs(self):
        text = HEADER + frame(0)
        self.write("a/frames-1.txt", text)
        self.write("b/frames-1.txt", text.replace("00000000000000aa", "00000000000000ab"))
        self.write("da/ref-1-0-peers.txt", "# sfxt state dump: frame 0, peers\nChara::Detail::Actor #0 +0x4 0a0b0c0d\n"
                                           "Chara::Detail::Actor #1 +0x4 01020304\n")
        self.write("db/ref-1-0-peers.txt", "# sfxt state dump: frame 0, peers\nChara::Detail::Actor #0 +0x4 0a0b0c0d\n"
                                           "Chara::Detail::Actor #1 +0x4 01ff0304\n")
        code, out = self.run_diff(self.dir / "a", self.dir / "b", "--dumps-a", self.dir / "da", "--dumps-b", self.dir / "db")
        self.assertEqual(code, 1, out)
        self.assertIn("peers dump, first differing frame 0 of 0..0: 1 parts", out)
        self.assertIn("Chara::Detail::Actor #1: +0x5..+0x6: 02/ff", out)

    def test_a_record_cut_mid_line_ends_there(self):
        text = HEADER + "".join(frame(n) for n in range(3))
        code, out = self.run_diff(self.write("a/frames-1.txt", text + "e 3 P AI::Detail::Actor#0=5e98"),
                                  self.write("b/frames-1.txt", text))
        self.assertEqual(code, 0, out)

    def test_bad_usage_and_bad_lines(self):
        self.assertEqual(self.run_diff()[0], 2)
        bad = self.write("x/frames-1.txt", HEADER + "f 0 1 -\n")
        code, _ = self.run_diff(bad, bad)
        self.assertEqual(code, 2)


if __name__ == "__main__":
    unittest.main()
