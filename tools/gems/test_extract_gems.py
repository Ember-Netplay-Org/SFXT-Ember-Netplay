"""Tests for extract_gems.py on a synthetic PE. Run: python tools/gems/test_extract_gems.py"""
import json
import struct
import sys
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import extract_gems as eg  # noqa: E402

IMAGE_BASE = 0x400000
SECT_VA = 0x1000     # the one section's VirtualAddress
SECT_RAW = 0x400     # its file offset: header + 0xE0-byte optional header + section table fit before it


def pe_image(body):
    """A minimal PE: MZ and headers at 0, one section holding `body` at file
    offset SECT_RAW. VA of file offset o is o - SECT_RAW + SECT_VA + IMAGE_BASE."""
    data = bytearray(max(SECT_RAW + len(body), 0x200))
    data[0:2] = b"MZ"
    pe = 0x80
    data[0x3C:0x40] = struct.pack("<I", pe)
    data[pe:pe + 4] = b"PE\0\0"
    data[pe + 6:pe + 8] = struct.pack("<H", 1)             # one section
    data[pe + 20:pe + 22] = struct.pack("<H", 0xE0)        # optional header size
    data[pe + 52:pe + 56] = struct.pack("<I", IMAGE_BASE)  # ImageBase at optional header +28
    sec = pe + 24 + 0xE0
    data[sec:sec + 8] = b".text\0\0\0"
    data[sec + 8:sec + 24] = struct.pack("<IIII", len(body), SECT_VA, len(body), SECT_RAW)
    data[SECT_RAW:SECT_RAW + len(body)] = body
    return bytes(data)


def va_of_file(offset):
    return offset - SECT_RAW + SECT_VA + IMAGE_BASE


def words(*values):
    return struct.pack("<" + "H" * len(values), *values)


def build_image():
    """A synthetic exe with two gem records (one boost with two effects, one
    assist with none), their keys, and two sample rows, and the layout that
    finds them. The records and the strings all live in the one section."""
    parts = []

    def place(raw):
        offset = SECT_RAW + sum(len(p) for p in parts)
        parts.append(raw)
        return offset

    def key(name):
        return va_of_file(place(name.encode("ascii") + b"\0"))

    name_a, eff_b, cond_c, pen_d = (key(n) for n in ("ID_A", "ID_B", "ID_C", "ID_D"))
    params = [
        # id kind cat slots durlo durhi e1 m1 e2 m2 e3 m3 ck unused cc pk amt unused
        words(1, 1, 3, 2, 300, 0, 2, 100, 4, 50, 0xFFFF, 0, 7, 0, 5, 1, 0xFFCE, 0),
        words(562, 0, 1, 1, 0, 0, 0xFFFF, 0, 0xFFFF, 0, 0xFFFF, 0, 0, 0, 0, 0xFFFF, 0, 0),
    ]
    param_off = place(b"".join(params))
    texts = [
        struct.pack("<14I", 1, name_a, 2, 0xFFFFFFF9, eff_b, 2, 0, 0, 0, 0,
                    cond_c, pen_d, 3, 521),
        struct.pack("<14I", 562, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 9),
    ]
    text_off = place(b"".join(texts))
    sample_off = place(b"RYU\0" + words(1, 19, 0xFFFF) + words(10, 204, 0xFFFF)
                       + b"KEN\0" + words(6, 0xFFFF, 0xFFFF) + words(131, 132, 133))
    layout = eg.Layout(param_va=va_of_file(param_off), text_va=va_of_file(text_off),
                       sample_va=va_of_file(sample_off), gem_count=2, sample_count=2)
    return eg.Image(pe_image(b"".join(parts))), layout


def patch(image, va, raw):
    """Overwrites the bytes at virtual address va."""
    image.data = bytearray(image.data)
    start = va - IMAGE_BASE - SECT_VA + SECT_RAW
    image.data[start:start + len(raw)] = raw


class ImageTests(unittest.TestCase):
    def setUp(self):
        self.image, self.layout = build_image()

    def test_va_maps_through_the_section(self):
        # The first param record sits at the top of the section body.
        chunk = self.image.at(self.layout.param_va, 4)
        self.assertEqual(chunk, words(1, 1))

    def test_va_outside_every_section_fails(self):
        for va in (va_of_file(SECT_RAW) - 1, IMAGE_BASE + SECT_VA + 0x2000, 0xDEAD0000):
            with self.assertRaises(eg.GemError, msg=hex(va)):
                self.image.at(va, 2)

    def test_a_span_past_the_end_of_the_section_fails(self):
        with self.assertRaises(eg.GemError):
            self.image.at(va_of_file(len(self.image.data) - 1), 4)

    def test_pointer_zero_and_a_single_space_mean_no_key(self):
        body = bytearray(0x200)
        body[0:2] = b" \0"
        body[8:13] = b"ID_A\0"
        image = eg.Image(pe_image(bytes(body)))
        self.assertEqual(image.string(0), "")
        self.assertEqual(image.string(va_of_file(SECT_RAW)), "")
        self.assertEqual(image.string(va_of_file(SECT_RAW + 8)), "ID_A")

    def test_an_unterminated_string_fails(self):
        body = bytearray(0x200)
        body[0:64] = b"a" * 64
        with self.assertRaises(eg.GemError):
            eg.Image(pe_image(bytes(body))).string(va_of_file(SECT_RAW))

    def test_not_a_pe_is_refused(self):
        for data in (b"", b"nope", b"MZ" + b"\0" * 0x300):
            with self.assertRaises(eg.GemError, msg=repr(data[:4])):
                eg.Image(data)


class RecordTests(unittest.TestCase):
    def setUp(self):
        self.image, self.layout = build_image()

    def test_param_record_reads_every_field(self):
        gem = eg.parse_param(self.image, self.layout, 0)
        self.assertEqual(gem["id"], 1)
        self.assertEqual(gem["kind"], "boost")
        self.assertEqual(gem["category"], 3)
        self.assertEqual(gem["slots"], 2)
        self.assertEqual(gem["durationFrames"], 300)
        self.assertEqual(gem["effects"], [{"type": 2, "magnitude": 100}, {"type": 4, "magnitude": 50},
                                          {"type": -1, "magnitude": 0}])
        self.assertEqual(gem["condition"], {"kind": 7, "variant": 0, "count": 5})
        self.assertEqual(gem["penalty"], {"kind": 1, "amount": -50})

    def test_kind_zero_is_an_assist_without_effects(self):
        gem = eg.parse_param(self.image, self.layout, 1)
        self.assertEqual(gem["kind"], "assist")
        self.assertEqual({effect["type"] for effect in gem["effects"]}, {-1})
        self.assertEqual(gem["durationFrames"], 0)

    def test_a_param_record_the_game_cannot_have_fails(self):
        for word, value in ((1, 7), (3, 0), (3, 4), (17, 1)):  # kind, slot cost low and high, the unused word
            image, layout = build_image()
            patch(image, layout.param_va + 2 * word, struct.pack("<H", value))
            with self.assertRaises(eg.GemError, msg=f"word {word} = {value}"):
                eg.parse_param(image, layout, 0)

    def test_text_record_reads_keys_and_display(self):
        text = eg.parse_text(self.image, self.layout, 0)
        self.assertEqual(text["id"], 1)
        self.assertEqual(text["nameKey"], "ID_A")
        self.assertEqual(text["effectKeys"], [("ID_B", 2), ("", 0), ("", 0)])
        self.assertEqual(text["conditionKey"], "ID_C")
        self.assertEqual(text["penaltyKey"], "ID_D")
        self.assertEqual(text["penaltyDisplay"], 3)
        self.assertEqual(text["number"], 521)
        self.assertEqual(text["level"], -7)

    def test_an_empty_text_record_has_no_keys(self):
        text = eg.parse_text(self.image, self.layout, 1)
        self.assertEqual(text["nameKey"], "")
        self.assertEqual(text["conditionKey"], "")
        self.assertEqual(text["level"], 0)

    def test_merge_joins_the_tables_and_drops_empty_effect_slots(self):
        gems = eg.merge_gems(self.image, self.layout)
        self.assertEqual(len(gems), 2)
        self.assertEqual(gems[0]["effects"],
                         [{"type": 2, "magnitude": 100, "textKey": "ID_B", "display": 2},
                          {"type": 4, "magnitude": 50, "textKey": "", "display": 0}])
        self.assertEqual(gems[0]["condition"],
                         {"kind": 7, "variant": 0, "count": 5, "textKey": "ID_C"})
        self.assertEqual(gems[1]["id"], 562)
        self.assertEqual(gems[1]["effects"], [])
        self.assertEqual(gems[1]["nameKey"], "")

    def test_an_effect_keeps_its_own_slots_key_when_an_earlier_slot_is_empty(self):
        image, layout = build_image()
        patch(image, layout.param_va + 16, struct.pack("<H", 0xFFFF))  # w8: the second slot's type, none
        patch(image, layout.param_va + 20, words(6, 7))                # w10, w11: the third slot's type and magnitude
        patch(image, layout.text_va + 32, image.at(layout.text_va + 40, 4))  # f8: the third slot's key, as f10's ("ID_C")
        self.assertEqual(eg.merge_gems(image, layout)[0]["effects"],
                         [{"type": 2, "magnitude": 100, "textKey": "ID_B", "display": 2},
                          {"type": 6, "magnitude": 7, "textKey": "ID_C", "display": 0}])

    def test_an_id_mismatch_fails_loudly(self):
        image, layout = build_image()
        patch(image, layout.text_va + 56, struct.pack("<H", 999))
        with self.assertRaises(eg.GemError) as caught:
            eg.merge_gems(image, layout)
        self.assertIn("does not match", str(caught.exception))

    def test_samples_drop_empty_slots(self):
        self.assertEqual(eg.parse_samples(self.image, self.layout),
                         {"RYU": [[1, 19], [10, 204]], "KEN": [[6], [131, 132, 133]]})

    def test_an_empty_sample_unit_fails(self):
        image, layout = build_image()
        patch(image, layout.sample_va + 16 + 4, b"\xff\xff" * 3)
        with self.assertRaises(eg.GemError):
            eg.parse_samples(image, layout)

    def test_a_repeated_char_code_fails(self):
        image, layout = build_image()
        patch(image, layout.sample_va + 16, b"RYU\0")
        with self.assertRaises(eg.GemError):
            eg.parse_samples(image, layout)

    def test_gem_data_refuses_any_exe_but_the_game_one(self):
        with self.assertRaises(eg.GemError) as caught:
            eg.gem_data(b"not the game")
        self.assertIn("sha256 is", str(caught.exception))


def sample_data():
    return {
        "source": "SFTK.exe",
        "sha256": "ab" * 32,
        "gems": [
            {"id": 1, "kind": "boost", "category": 3, "slots": 2, "durationFrames": 300,
             "effects": [{"type": 2, "magnitude": 100, "textKey": "ID_B", "display": 2},
                         {"type": 4, "magnitude": 50, "textKey": "", "display": 0}],
             "condition": {"kind": 7, "count": 5, "textKey": "ID_C"},
             "penalty": {"kind": 1, "amount": -50, "textKey": "ID_D", "display": 3},
             "nameKey": "ID_A", "flag": 2, "level": -7, "number": 521},
            {"id": 562, "kind": "assist", "category": 1, "slots": 1, "durationFrames": 0,
             "effects": [],
             "condition": {"kind": 0, "count": 0, "textKey": ""},
             "penalty": {"kind": -1, "amount": 0, "textKey": "", "display": 0},
             "nameKey": "", "flag": 0, "level": 0, "number": 9},
        ],
        "samples": {"RYU": [[1, 19], [10, 204]], "KEN": [[6], [131, 132, 133]]},
    }


class RenderTests(unittest.TestCase):
    def test_rendering_is_deterministic(self):
        data = sample_data()
        copy = json.loads(json.dumps(data))
        self.assertEqual(eg.to_json(data), eg.to_json(copy))
        self.assertEqual(eg.to_inc(data), eg.to_inc(copy))
        self.assertEqual(eg.to_json(data), eg.to_json(data))
        self.assertEqual(eg.to_inc(data), eg.to_inc(data))

    def test_json_keys_keep_their_order_and_end_with_a_newline(self):
        data = sample_data()
        text = eg.to_json(data)
        self.assertTrue(text.endswith("}\n"))
        for key in data["gems"][0]:
            self.assertIn(f'"{key}"', text)
        self.assertLess(text.index('"id"'), text.index('"kind"'))
        self.assertLess(text.index('"number"'), text.index('"samples"'))

    def test_inc_writes_absent_effects_as_zeroed_slots(self):
        text = eg.to_inc(sample_data())
        self.assertIn("{{2, 100, \"ID_B\", 2}, {4, 50, \"\", 0}, {-1, 0, \"\", 0}}", text)
        self.assertIn("{{-1, 0, \"\", 0}, {-1, 0, \"\", 0}, {-1, 0, \"\", 0}}", text)
        self.assertIn("\t{1, GemKind::Boost, 3, 2, 300,", text)
        self.assertIn("{7, 5, \"ID_C\"}, {1, -50, \"ID_D\", 3}, \"ID_A\", 2, -7, 521},", text)
        self.assertIn("\t{562, GemKind::Assist, 1, 1, 0,", text)
        self.assertIn(f"constexpr const char kGemDataSha256[] = \"{'ab' * 32}\";", text)

    def test_samples_pad_the_third_id_with_k_no_gem(self):
        text = eg.to_inc(sample_data())
        self.assertIn('{"RYU", {{{{1, 19, kNoGem}}, {{10, 204, kNoGem}}}}},', text)
        self.assertIn('{"KEN", {{{{6, kNoGem, kNoGem}}, {{131, 132, 133}}}}},', text)


class RepoFilesTests(unittest.TestCase):
    """The files in the repo are the tool's own output (what --check without an exe verifies)."""

    def test_the_json_and_the_tables_are_what_the_tool_writes(self):
        data = json.loads(eg.JSON_OUT.read_text(encoding="utf-8"))
        self.assertEqual(eg.JSON_OUT.read_bytes(), eg.to_json(data).encode("utf-8"))
        self.assertEqual(eg.INC_OUT.read_bytes(), eg.to_inc(data).encode("utf-8"))
        self.assertEqual(data["sha256"], eg.EXE_SHA256)
        self.assertEqual(len(data["gems"]), eg.GAME_LAYOUT.gem_count)
        self.assertEqual(len(data["samples"]), eg.GAME_LAYOUT.sample_count)


if __name__ == "__main__":
    unittest.main()