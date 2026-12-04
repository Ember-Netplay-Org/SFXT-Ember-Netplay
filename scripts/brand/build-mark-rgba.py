"""Builds assets/brand/sfxt-ember-mark.rgba, the shell's header mark, from assets/brand/sfxt-ember-mark.png (requires
Pillow): the mark fitted into a 128 x 128 transparent square at its own proportions, as raw RGBA rows, which the Ember
library's cmake/sf4e_embed.cmake embeds (Branding::mark). Normal builds use the checked-in file.

  python -I scripts/brand/build-mark-rgba.py            rewrite assets/brand/sfxt-ember-mark.rgba
  python -I scripts/brand/build-mark-rgba.py --check    fail when the checked-in file differs from a rebuild
"""
import sys
from pathlib import Path

from PIL import Image

ROOT = Path(__file__).resolve().parents[2]
SOURCE = ROOT / "assets" / "brand" / "sfxt-ember-mark.png"
OUT = ROOT / "assets" / "brand" / "sfxt-ember-mark.rgba"
SIDE = 128


def build():
    mark = Image.open(SOURCE).convert("RGBA")
    mark.thumbnail((SIDE, SIDE), Image.Resampling.LANCZOS)
    square = Image.new("RGBA", (SIDE, SIDE), (0, 0, 0, 0))
    square.paste(mark, ((SIDE - mark.width) // 2, (SIDE - mark.height) // 2), mark)
    return square.tobytes()


def main(argv):
    pixels = build()
    if "--check" in argv:
        if not OUT.exists() or OUT.read_bytes() != pixels:
            sys.exit(f"{OUT} differs from a rebuild of {SOURCE}")
        return
    OUT.write_bytes(pixels)


if __name__ == "__main__":
    main(sys.argv[1:])
