"""Builds SFxT Ember's icon and Steam artwork in assets/brand/ from Ember's own artwork (requires Pillow).

Ember's mark (src/ui/ember.png) and menu background (assets/brand/ember-menu-background.png) are recoloured the way
the room screen recolours Ember's palette (src/sfxt/ui/RoomScreen.cxx UseLook): Ember's orange becomes SFxT's red,
hue turned and lightness kept, while the cream and ink greys stay. Then they are laid out at the sizes Steam uses
for a non-Steam shortcut and in a 16-256 .ico for Windows; the recoloured background is also the shell's own menu
backdrop (ProductIdentity's menuBackdrop, sfxt-ember-menu-background.png, which the build puts beside the sidecar). Same structure as Ember's scripts/build-ember-brand.py:
normal builds use the checked-in files and need neither Python nor Pillow.

  python scripts/brand/build-sfxt-brand.py            rewrite assets/brand/
  python scripts/brand/build-sfxt-brand.py --check    rebuild in memory and fail when a checked-in file is missing,
                                                      has the wrong size, or differs visibly from the rebuild
"""
import argparse
import colorsys
import io
import sys
from pathlib import Path

from PIL import Image, ImageChops, ImageDraw, ImageFont, ImageStat

ROOT = Path(__file__).resolve().parents[2]
EMBER = ROOT / "ember"
OUT = ROOT / "assets" / "brand"
MARK_SOURCE = EMBER / "src/ui/ember.png"
BACKGROUND_SOURCE = EMBER / "assets/brand/ember-menu-background.png"
FONT = EMBER / "src/ui/fonts/Inter-SemiBold.ttf"

# SFxT's red accent and the dark ground it tints, the values RoomScreen.cxx gives v2::SetPalette.
RED = (255, 85, 85)
RED_LIGHT = (255, 120, 104)
GROUND = (58, 32, 31)        # red.header: the icon's tile
CREAM = (243, 235, 221)      # Ember's mark colour (ember-mark.svg #F3EBDD), kept for the wordmark
# Ember's orange is hue 24 deg (#FF8738); SFxT's red is hue 0. Only clearly coloured pixels turn: the cream mark
# (saturation 0.09) and the ink landscape stay as drawn.
HUE_TURN = -24 / 360
MIN_SATURATION = 0.35

# Steam's picture sizes for a library entry (the ones Steam's own "Set custom artwork" crops to).
WIDE = (920, 430)
PORTRAIT = (600, 900)
HERO = (1920, 620)
# The shell's menu backdrop: Ember's background at its own size (SF4 and SFV Ember's are 2048 x 1152 too).
MENU_BACKGROUND = (2048, 1152)
# The logo is cropped to its content: Steam scales it to a percent of the hero, so margins would only shrink it.
LOGO_HEIGHT = 400
ICON = 256
ICO_SIZES = (16, 24, 32, 48, 64, 128, 256)
# The largest per-channel mean difference --check accepts: font hinting and Lanczos rounding differ a little
# between Pillow builds; a changed layout or colour moves the mean by far more.
CHECK_TOLERANCE = 1.5


def turn_hue(image):
    """Ember orange to SFxT red, per pixel, alpha untouched."""
    rgba = image.convert("RGBA")
    table = {}
    pixels = []
    for r, g, b, a in rgba.getdata():
        key = (r, g, b)
        if key not in table:
            h, s, v = colorsys.rgb_to_hsv(r / 255, g / 255, b / 255)
            if s >= MIN_SATURATION:
                r2, g2, b2 = colorsys.hsv_to_rgb((h + HUE_TURN) % 1.0, s, v)
                table[key] = (round(r2 * 255), round(g2 * 255), round(b2 * 255))
            else:
                table[key] = key
        pixels.append(table[key] + (a,))
    out = Image.new("RGBA", rgba.size)
    out.putdata(pixels)
    return out


def cover(image, size, anchor_x=0.5):
    """Scale to cover size and crop; anchor_x picks which part of a too-wide picture stays (1.0 = the right edge,
    where Ember's background has its mountains and brush arc)."""
    scale = max(size[0] / image.width, size[1] / image.height)
    scaled = image.resize((round(image.width * scale), round(image.height * scale)), Image.Resampling.LANCZOS)
    left = round((scaled.width - size[0]) * anchor_x)
    top = (scaled.height - size[1]) // 2
    return scaled.crop((left, top, left + size[0], top + size[1]))


def fit(image, height):
    return image.resize((round(image.width * height / image.height), height), Image.Resampling.LANCZOS)


def shade_bottom(image, strength):
    """Darkens towards the bottom edge so the wordmark there reads over the mountains."""
    w, h = image.size
    alpha = Image.linear_gradient("L").resize((w, h)).point(lambda v: round(v * strength))  # 0 at the top
    dark = Image.new("RGBA", (w, h), (0, 0, 0, 255))
    dark.putalpha(alpha)
    return Image.alpha_composite(image, dark)

def wordmark(height, colour=CREAM):
    """'SFxT' over 'EMBER NETPLAY', transparent, height px tall."""
    top = ImageFont.truetype(str(FONT), round(height * 0.62))
    bottom = ImageFont.truetype(str(FONT), round(height * 0.24))
    gap = round(height * 0.06)
    tb = top.getbbox("SFxT")
    bb = bottom.getbbox("EMBER NETPLAY")
    width = max(tb[2] - tb[0], bb[2] - bb[0])
    out = Image.new("RGBA", (width, height), (0, 0, 0, 0))
    draw = ImageDraw.Draw(out)
    draw.text((-tb[0], -tb[1]), "SFxT", font=top, fill=colour)
    # The 'x' in the accent colour, so the one letter that is not a word reads as the cross of the two series.
    draw.text((-tb[0] + top.getlength("SF"), -tb[1]), "x", font=top, fill=RED)
    draw.text((-tb[0] + top.getlength("SFx"), -tb[1]), "T", font=top, fill=colour)
    draw.text((-bb[0], (tb[3] - tb[1]) + gap - bb[1]), "EMBER NETPLAY", font=bottom, fill=RED_LIGHT)
    return out.crop(out.getbbox())


def lockup(mark, height):
    """Mark and wordmark side by side, vertically centred, transparent."""
    m = fit(mark, height)
    w = wordmark(round(height * 0.62))
    gap = round(height * 0.12)
    out = Image.new("RGBA", (m.width + gap + w.width, height), (0, 0, 0, 0))
    out.alpha_composite(m, (0, 0))
    out.alpha_composite(w, (m.width + gap, (height - w.height) // 2))
    return out


def tile_icon(mark, size):
    """The mark on a rounded red-black tile: the bare cream mark vanishes on Steam's light list view and the Deck's
    left bar, a tile reads on both."""
    out = Image.new("RGBA", (size, size), (0, 0, 0, 0))
    ImageDraw.Draw(out).rounded_rectangle((0, 0, size - 1, size - 1), radius=round(size * 0.18), fill=GROUND + (255,))
    inner = fit(mark, round(size * 0.84))
    out.alpha_composite(inner, ((size - inner.width) // 2, (size - inner.height) // 2))
    return out


def build():
    """Every output file name and its bytes."""
    with Image.open(MARK_SOURCE) as m, Image.open(BACKGROUND_SOURCE) as b:
        mark = turn_hue(m)
        background = turn_hue(b)
    mark = mark.crop(mark.getbbox())

    files = {}

    def png(name, image):
        buf = io.BytesIO()
        image.save(buf, "PNG", optimize=True)
        files[name] = buf.getvalue()

    icon = tile_icon(mark, ICON)
    png("sfxt-ember-icon.png", icon)
    buf = io.BytesIO()
    # Pillow scales the 256 tile down for each size; the tile's flat ground keeps the 16 px one legible.
    icon.save(buf, "ICO", sizes=[(s, s) for s in ICO_SIZES])
    files["sfxt-ember.ico"] = buf.getvalue()
    png("sfxt-ember-mark.png", mark)

    hero = cover(background, HERO, anchor_x=1.0)
    png("sfxt-ember-hero.png", hero.convert("RGB"))

    # The left of Ember's background is near black already: the lockup needs no shade there.
    wide = cover(background, WIDE, anchor_x=1.0)
    lock = lockup(mark, round(WIDE[1] * 0.46))
    wide.alpha_composite(lock, (round(WIDE[0] * 0.06), (WIDE[1] - lock.height) // 2))
    png("sfxt-ember-wide.png", wide.convert("RGB"))

    portrait = shade_bottom(cover(background, PORTRAIT, anchor_x=0.82), 0.92)
    m = fit(mark, round(PORTRAIT[0] * 0.62))
    portrait.alpha_composite(m, ((PORTRAIT[0] - m.width) // 2, round(PORTRAIT[1] * 0.12)))
    w = wordmark(round(PORTRAIT[1] * 0.17))
    portrait.alpha_composite(w, ((PORTRAIT[0] - w.width) // 2, round(PORTRAIT[1] * 0.66)))
    png("sfxt-ember-portrait.png", portrait.convert("RGB"))

    logo = lockup(mark, LOGO_HEIGHT)
    png("sfxt-ember-logo.png", logo)

    png("sfxt-ember-menu-background.png", cover(background, MENU_BACKGROUND).convert("RGB"))
    return files


EXPECTED_SIZES = {
    "sfxt-ember-icon.png": (ICON, ICON), "sfxt-ember-wide.png": WIDE, "sfxt-ember-portrait.png": PORTRAIT,
    "sfxt-ember-hero.png": HERO, "sfxt-ember-menu-background.png": MENU_BACKGROUND,
}


def check(files):
    problems = []
    for name, data in files.items():
        path = OUT / name
        if not path.exists():
            problems.append("%s is missing" % name)
            continue
        with Image.open(path) as have, Image.open(io.BytesIO(data)) as want:
            if name in EXPECTED_SIZES and have.size != EXPECTED_SIZES[name]:
                problems.append("%s is %dx%d, Steam wants %dx%d" % ((name,) + have.size + EXPECTED_SIZES[name]))
            if name.endswith(".ico"):
                sizes = sorted(have.info.get("sizes", ()))
                if sizes != sorted((s, s) for s in ICO_SIZES):
                    problems.append("%s has sizes %s" % (name, sizes))
                continue
            if have.size != want.size:
                problems.append("%s differs in size from the rebuild" % name)
                continue
            diff = ImageStat.Stat(ImageChops.difference(have.convert("RGBA"), want.convert("RGBA"))).mean
            if max(diff) > CHECK_TOLERANCE:
                problems.append("%s differs from the rebuild (mean %.2f); run build-sfxt-brand.py" % (name, max(diff)))
    return problems


def main():
    p = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    p.add_argument("--check", action="store_true")
    a = p.parse_args()
    for source in (MARK_SOURCE, BACKGROUND_SOURCE, FONT):
        if not source.exists():
            sys.exit("%s is missing: git submodule update --init" % source)
    files = build()
    if a.check:
        problems = check(files)
        for line in problems:
            print("brand: " + line, file=sys.stderr)
        print("brand: %d files checked, %d problems" % (len(files), len(problems)))
        return 1 if problems else 0
    OUT.mkdir(parents=True, exist_ok=True)
    for name, data in files.items():
        (OUT / name).write_bytes(data)
        print("wrote assets/brand/%s (%d bytes)" % (name, len(data)))
    return 0


if __name__ == "__main__":
    sys.exit(main())
