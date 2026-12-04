"""Self-tests for address_table.py: each row kind, the errors, and the battle address table itself."""
import os
import sys
import tempfile
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import address_table as at  # noqa: E402

BATTLE = os.path.join(HERE, "..", "src", "game", "BattleAddresses.inc")
TABLES = [BATTLE, os.path.join(HERE, "..", "src", "game", "PortAddresses.inc"), os.path.join(HERE, "..", "src", "sfxt", "GuestSites.inc")]


class RowTests(unittest.TestCase):
    def test_each_kind(self):
        code = at.parse_row('CODE(system, update, 0x831140, 0x82BF50, "55 8B ?? 39")', 3)
        self.assertEqual((code.kind, code.label, code.values, code.args, code.line),
                         ("CODE", "system.update", (0x831140, 0x82BF50), {"signature": "55 8B ?? 39"}, 3))
        self.assertEqual(code.value("community"), 0x82BF50)
        self.assertEqual(at.parse_row('VTABLE(a, b, 0x1, 0x0, ".?AVX@@")', 1).args, {"rtti": ".?AVX@@"})
        self.assertEqual(at.parse_row("DATA(a, b, 0x10, 0x20)", 1).values, (0x10, 0x20))
        self.assertEqual(at.parse_row("OFFSET(a, b, 0x10, 0)", 1).values, (0x10, 0))
        ring = at.parse_row("RING(objects, timeDirector, 0x58)", 1)
        self.assertEqual((ring.values, ring.args), ((), {"key": 0x58}))
        self.assertEqual(at.parse_row("SEED(a, b, 0x1, 0x2, 0x30)", 1).args, {"offset": 0x30})
        site = at.parse_row('SITE(select, whc1, 0, 0x9BE42C, "WHC", "05", "00")', 1)
        self.assertEqual((site.values, site.args), ((0, 0x9BE42C), {"guest": "WHC", "orig": "05", "patched": "00"}))
        self.assertEqual(at.parse_row('SITE(one, hook, 0, 0x1, "ANY", "E8 00", "")', 1).args["patched"], "")
        self.assertEqual(at.parse_row('TEXT(guests, empty, 0, 0x2, "")', 1).args, {"text": ""})

    def test_comments_and_blank_lines_are_no_row(self):
        self.assertIsNone(at.parse_row("// CODE(a, b, 0x1, 0x2, \"x\")\n", 1))
        self.assertIsNone(at.parse_row("   \n", 1))

    def test_a_row_that_does_not_fit_its_kind_is_an_error(self):
        for bad in ('CODE(a, b, 0x1, 0x2)', 'DATA(a, b, 0x1, 0x2, "x")', 'RING(a, b, "x")', 'VTABLE(a, b, 0x1, 0x2, x)',
                    'WHAT(a, b)', 'CODE(a, b, 0x1, 0x2, "x', '#define CODE(a)', 'DATA(a b, c, 0x1, 0x2)'):
            with self.assertRaises(ValueError, msg=bad):
                at.parse_row(bad, 1)

    def test_read_names_the_file_and_line(self):
        with tempfile.TemporaryDirectory() as d:
            path = os.path.join(d, "Table.inc")
            with open(path, "w", encoding="utf-8") as f:
                f.write("// header\nDATA(a, b, 0x1, 0x2)\nDATA(a, c, 0x1)\n")
            with self.assertRaisesRegex(at.TableError, "line 3"):
                at.read(path)

    def test_the_battle_table_reads_and_its_ring_and_seed_rows_name_vtable_rows(self):
        table = at.read(BATTLE)
        self.assertTrue(table.of("CODE") and table.of("VTABLE") and table.of("RING") and table.of("SEED"))
        for row in table.of("RING") + table.of("SEED"):
            self.assertEqual(table.get("VTABLE", row.group, row.field).kind, "VTABLE")
        with self.assertRaises(at.TableError):
            table.get("VTABLE", "no", "suchRow")

    def test_every_table_check_addresses_checks_reads(self):
        for path in TABLES:
            self.assertTrue(at.read(path).rows, path)


if __name__ == "__main__":
    unittest.main()
