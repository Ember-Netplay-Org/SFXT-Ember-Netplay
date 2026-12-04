"""Contact sheets of the pictures SFxT Ember's picker takes from the player's game.

The art pipeline (src/ember/SfxtArtFiles, SfxtArchive, SfxtPortraits) decides which file and which entry is each
fighter's face and each stage's picture. Its developer program, SfxtArtProbe, runs that pipeline against a game folder
and writes what it found to a scratch folder: one DDS per picture and a manifest.tsv. This tool turns that folder into
PNG contact sheets, so the mapping can be looked at. It decodes the DDS formats the game's UI uses (DXT1, DXT5 and
32-bit BGRA, no mips needed) with the standard library alone.

    python -I tools/art/dump_art.py <probe output folder>      # writes <folder>/sheets/*.png
    python -I tools/art/dump_art.py --self-test

Never point it at the repository or the game's folder: it writes only under the probe's output folder.
"""

import os
import struct
import sys
import zlib

DDS_HEADER = 128
LARGEST_SIDE = 4096


def _u32(data, offset):
    return struct.unpack_from("<I", data, offset)[0]


def _rgb565(value):
    r, g, b = (value >> 11) & 31, (value >> 5) & 63, value & 31
    return (r << 3 | r >> 2, g << 2 | g >> 4, b << 3 | b >> 2)


def _colour_block(block, rgba, width, x0, y0, opaque_only):
    c0, c1 = struct.unpack_from("<HH", block, 0)
    p0, p1 = _rgb565(c0), _rgb565(c1)
    if c0 > c1 or opaque_only:
        p2 = tuple((2 * a + b) // 3 for a, b in zip(p0, p1))
        p3 = tuple((a + 2 * b) // 3 for a, b in zip(p0, p1))
        palette = [p0 + (255,), p1 + (255,), p2 + (255,), p3 + (255,)]
    else:
        p2 = tuple((a + b) // 2 for a, b in zip(p0, p1))
        palette = [p0 + (255,), p1 + (255,), p2 + (255,), (0, 0, 0, 0)]
    bits = _u32(block, 4)
    for i in range(16):
        x, y = x0 + (i & 3), y0 + (i >> 2)
        o = (y * width + x) * 4
        rgba[o:o + 4] = bytes(palette[(bits >> (2 * i)) & 3])


def _alpha_block(block, rgba, width, x0, y0):
    a0, a1 = block[0], block[1]
    if a0 > a1:
        alphas = [a0, a1] + [((6 - i) * a0 + (1 + i) * a1) // 7 for i in range(6)]
    else:
        alphas = [a0, a1] + [((4 - i) * a0 + (1 + i) * a1) // 5 for i in range(4)] + [0, 255]
    bits = int.from_bytes(block[2:8], "little")
    for i in range(16):
        x, y = x0 + (i & 3), y0 + (i >> 2)
        rgba[(y * width + x) * 4 + 3] = alphas[(bits >> (3 * i)) & 7]


def decode_dds(data):
    """(width, height, RGBA bytes) of a DDS the game's UI uses; ValueError for anything else."""
    if len(data) < DDS_HEADER or data[:4] != b"DDS " or _u32(data, 4) != 124:
        raise ValueError("not a DDS")
    height, width = _u32(data, 12), _u32(data, 16)
    if not (0 < width <= LARGEST_SIDE and 0 < height <= LARGEST_SIDE) or width % 4 or height % 4:
        raise ValueError("unexpected size %dx%d" % (width, height))
    flags, fourcc, bits = _u32(data, 80), data[84:88], _u32(data, 88)
    body = memoryview(data)[DDS_HEADER:]
    rgba = bytearray(width * height * 4)
    if flags & 4 and fourcc in (b"DXT1", b"DXT5"):
        step = 8 if fourcc == b"DXT1" else 16
        if len(body) < (width // 4) * (height // 4) * step:
            raise ValueError("cut short")
        offset = 0
        for by in range(0, height, 4):
            for bx in range(0, width, 4):
                block = body[offset:offset + step]
                if fourcc == b"DXT1":
                    _colour_block(block, rgba, width, bx, by, False)
                else:
                    _colour_block(block[8:], rgba, width, bx, by, True)
                    _alpha_block(block, rgba, width, bx, by)
                offset += step
        return width, height, bytes(rgba)
    if flags & 0x40 and bits == 32 and _u32(data, 92) == 0xFF0000 and _u32(data, 100) == 0xFF:
        if len(body) < width * height * 4:
            raise ValueError("cut short")
        for i in range(width * height):
            b, g, r, a = body[i * 4:i * 4 + 4]
            rgba[i * 4:i * 4 + 4] = bytes((r, g, b, a if flags & 1 else 255))
        return width, height, bytes(rgba)
    raise ValueError("unsupported format %r/%d" % (bytes(fourcc), bits))


def write_png(path, width, height, rgba):
    rows = b"".join(b"\0" + rgba[y * width * 4:(y + 1) * width * 4] for y in range(height))

    def chunk(kind, payload):
        return struct.pack(">I", len(payload)) + kind + payload + struct.pack(">I", zlib.crc32(kind + payload))

    with open(path, "wb") as out:
        out.write(b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", width, height, 8, 6, 0, 0, 0)))
        out.write(chunk(b"IDAT", zlib.compress(rows, 6)) + chunk(b"IEND", b""))


class Sheet:
    """A grid of cells on a neutral ground, each a picture scaled to fit (nearest) over its caption bar."""

    GROUND, CELL, CAPTION = (38, 34, 36, 255), (58, 52, 54, 255), (24, 22, 23, 255)

    def __init__(self, columns, cell_width, cell_height, count):
        self.columns, self.cw, self.ch = columns, cell_width, cell_height
        rows = max(1, (count + columns - 1) // columns)
        self.width, self.height = columns * (cell_width + 8) + 8, rows * (cell_height + 8) + 8
        self.rgba = bytearray(bytes(self.GROUND) * (self.width * self.height))

    def _fill(self, x0, y0, w, h, colour):
        line = bytes(colour) * w
        for y in range(y0, y0 + h):
            o = (y * self.width + x0) * 4
            self.rgba[o:o + w * 4] = line

    def place(self, index, picture, caption_colour):
        x0 = 8 + (index % self.columns) * (self.cw + 8)
        y0 = 8 + (index // self.columns) * (self.ch + 8)
        self._fill(x0, y0, self.cw, self.ch, self.CELL)
        self._fill(x0, y0 + self.ch - 6, self.cw, 6, caption_colour)
        if picture is None:
            return
        width, height, rgba = picture
        box_h = self.ch - 6
        scale = min(self.cw / width, box_h / height)
        dw, dh = max(1, int(width * scale)), max(1, int(height * scale))
        ox, oy = x0 + (self.cw - dw) // 2, y0 + (box_h - dh) // 2
        for y in range(dh):
            sy = min(height - 1, int(y / scale))
            for x in range(dw):
                sx = min(width - 1, int(x / scale))
                s = (sy * width + sx) * 4
                a = rgba[s + 3]
                if not a:
                    continue
                d = ((oy + y) * self.width + ox + x) * 4
                for c in range(3):
                    self.rgba[d + c] = (rgba[s + c] * a + self.rgba[d + c] * (255 - a)) // 255

    def save(self, path):
        write_png(path, self.width, self.height, bytes(self.rgba))


FOUND, MISSING = (96, 150, 96, 255), (190, 70, 60, 255)


def crop(picture, area):
    """The part `area` ("u0,v0,u1,v1" in fractions, or '-' for all) of a decoded picture."""
    if area == "-":
        return picture
    width, height, rgba = picture
    u0, v0, u1, v1 = (float(v) for v in area.split(","))
    x0, y0, x1, y1 = int(u0 * width), int(v0 * height), int(u1 * width), int(v1 * height)
    rows = [rgba[(y * width + x0) * 4:(y * width + x1) * 4] for y in range(y0, y1)]
    return x1 - x0, y1 - y0, b"".join(rows)


def read_manifest(folder):
    """The probe's rows: kind, id, code, name, status, file, entry, area, picture (the DDS it wrote, or '-')."""
    rows = []
    with open(os.path.join(folder, "manifest.tsv"), encoding="utf-8") as manifest:
        header = manifest.readline().rstrip("\n").split("\t")
        for line in manifest:
            rows.append(dict(zip(header, line.rstrip("\n").split("\t"))))
    return rows


def contact_sheets(folder):
    rows = read_manifest(folder)
    out = os.path.join(folder, "sheets")
    os.makedirs(out, exist_ok=True)
    kinds = {}
    for row in rows:
        kinds.setdefault(row["kind"], []).append(row)
    written = []
    for kind, entries in sorted(kinds.items()):
        wide = kind.startswith("stage")
        sheet = Sheet(6 if wide else 11, 200 if wide else 96, 120 if wide else 102, len(entries))
        legend = []
        for i, row in enumerate(entries):
            picture = None
            if row["picture"] != "-":
                with open(os.path.join(folder, row["picture"]), "rb") as dds:
                    picture = crop(decode_dds(dds.read()), row["area"])
            sheet.place(i, picture, FOUND if row["status"].startswith("found") else MISSING)
            legend.append("%2d %-4s %-32s %s %s" % (i, row["code"], row["name"], row["status"], row["entry"]))
        path = os.path.join(out, kind + ".png")
        sheet.save(path)
        with open(os.path.join(out, kind + ".txt"), "w", encoding="utf-8") as text:
            text.write("cells left to right, top to bottom; green bar found, red bar missing\n" + "\n".join(legend) + "\n")
        written.append(path)
    if os.path.exists(os.path.join(folder, "boards.txt")):
        written.append(board_sheet(folder, rows))
    return written


def board_sheet(folder, rows):
    """The fighter board as the game's layout places it (the probe's boards.txt), each cell the fighter's face, so the
    board EMBER_PICKER.md designs can be looked at, with 64-pixel faces as at 1280x720."""
    with open(os.path.join(folder, "boards.txt"), encoding="utf-8") as boards:
        grid = []
        for line in boards.read().split("\n\n")[0].splitlines()[1:]:
            if line.startswith("  ") and not line.strip().startswith("skipped"):
                grid.append(line.split())
    faces = {row["code"]: row for row in rows if row["kind"] == "fighter-face" and row["picture"] != "-"}
    sheet = Sheet(max(len(r) for r in grid), 64, 70, sum(len(r) for r in grid))
    for y, line in enumerate(grid):
        for x, code in enumerate(line):
            if code == "...":
                continue
            picture = None
            if code in faces:
                with open(os.path.join(folder, faces[code]["picture"]), "rb") as dds:
                    picture = decode_dds(dds.read())
            sheet.place(y * sheet.columns + x, picture, FOUND if code in faces or code == "RND" else MISSING)
    path = os.path.join(folder, "sheets", "board.png")
    sheet.save(path)
    return path


def self_test():
    # A 4x4 DXT1 block of the two endpoint colours, and a 32-bit BGRA pixel.
    block = struct.pack("<HHI", 0xF800, 0x001F, 0b01 << 2)
    header = bytearray(DDS_HEADER)
    header[:4], header[4:8] = b"DDS ", struct.pack("<I", 124)
    struct.pack_into("<II", header, 12, 4, 4)
    struct.pack_into("<I", header, 80, 4)
    header[84:88] = b"DXT1"
    w, h, rgba = decode_dds(bytes(header) + block)
    assert (w, h) == (4, 4) and rgba[0:4] == bytes((255, 0, 0, 255)) and rgba[4:8] == bytes((0, 0, 255, 255))
    plain = bytearray(DDS_HEADER)
    plain[:4], plain[4:8] = b"DDS ", struct.pack("<I", 124)
    struct.pack_into("<II", plain, 12, 4, 4)
    struct.pack_into("<IIIIIII", plain, 80, 0x41, 0, 32, 0xFF0000, 0xFF00, 0xFF, 0xFF000000)
    _, _, rgba = decode_dds(bytes(plain) + bytes((10, 20, 30, 40)) * 16)
    assert rgba[0:4] == bytes((30, 20, 10, 40))
    assert crop((4, 4, bytes(range(64))), "0.5,0.25,1,0.75") == (2, 2, bytes(range(24, 32)) + bytes(range(40, 48)))
    for bad in (b"", b"DDS " + bytes(200), bytes(header) + block[:4]):
        try:
            decode_dds(bad)
        except ValueError:
            continue
        raise AssertionError("accepted a bad DDS")
    print("dump_art self-test: ok")


def main(argv):
    if argv == ["--self-test"]:
        self_test()
        return 0
    if len(argv) != 1:
        print(__doc__)
        return 2
    for path in contact_sheets(argv[0]):
        print(path)
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
