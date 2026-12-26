"""Makes the two emoji fonts of assets/fonts, both with the line metrics of Noto Sans, so that emoji stand on the line of
the text around.

PrismEmoji-Color.ttf has the drawings of Twemoji as layers of plain outlines (COLR version 0), which FreeType draws at any
size. Each is under a code point of its own, the rule of include/prism/render/picture_letters.hpp:

    git clone --depth 1 --branch v17.0.3 https://github.com/jdecked/twemoji
    python scripts/make_emoji_font.py names twemoji/assets/svg SVG_DIR
    nanoemoji --build_dir OUT --color_format glyf_colr_0 --upem 1000 --width 1150 --ascender 950 --descender -200 \\
              --family "PRISM Emoji" --nokeep_glyph_names --output_file emoji.ttf SVG_DIR/*.svg     (10 minutes)
    python scripts/make_emoji_font.py color OUT/emoji.ttf assets/fonts/NotoSans-Regular.ttf assets/fonts/PrismEmoji-Color.ttf

NotoEmoji-Regular.ttf has the signs that stay letters unless a text asks for their picture, from the regular weight of
Google's variable Noto Emoji (https://github.com/google/fonts/tree/main/ofl/notoemoji):

    python scripts/make_emoji_font.py signs 'NotoEmoji[wght].ttf' assets/fonts/NotoSans-Regular.ttf assets/fonts/NotoEmoji-Regular.ttf

Needs fonttools, and nanoemoji for the first."""

import pathlib
import shutil
import sys

from fontTools import subset
from fontTools.ttLib import TTFont
from fontTools.varLib.instancer import instantiateVariableFont

AS_PICTURE = 0xFE0F


def picture_code(letter: int) -> int:
    return letter + (0xF8000 if letter < 0x2000 else 0xF0000 if letter < 0xE0000 else 0x1E000)


def names(drawings: str, out: str) -> None:
    """Copies of the files, each named by its code points as nanoemoji reads them."""
    pathlib.Path(out).mkdir()
    for file in pathlib.Path(drawings).glob("*.svg"):
        letters = [int(each, 16) for each in file.stem.split("-")]
        shutil.copy(file, pathlib.Path(out, "emoji_u" + "_".join(f"{picture_code(c):x}" for c in letters if c != AS_PICTURE) + ".svg"))


def on_the_line_of(font: TTFont, sans: TTFont) -> None:
    scale = font["head"].unitsPerEm / sans["head"].unitsPerEm
    up, down = round(sans["hhea"].ascent * scale), round(sans["hhea"].descent * scale)
    lines, os2 = font["hhea"], font["OS/2"]
    lines.ascent, lines.descent, lines.lineGap = up, down, 0
    os2.sTypoAscender, os2.sTypoDescender, os2.sTypoLineGap, os2.usWinAscent, os2.usWinDescent = up, down, 0, up, -down


def color(built: str, sans: str, out: str) -> None:
    font = TTFont(built)
    on_the_line_of(font, TTFont(sans))
    drawn = font["COLR"].ColorLayers
    for letter, glyph in font.getBestCmap().items():
        if glyph not in drawn and letter != 0x20:  # what only joins others: no gap where a font does not know what they make
            font["hmtx"][glyph] = (0, 0)
    font["name"].setName("Copyright 2019 Twitter, Inc and other contributors; the drawings are Twemoji's, CC-BY 4.0", 0, 3, 1, 0x409)
    font.save(out)


def signs(variable: str, sans: str, out: str) -> None:
    font = instantiateVariableFont(TTFont(variable), {"wght": 400})
    on_the_line_of(font, TTFont(sans))
    options = subset.Options(layout_features=["*"], notdef_outline=True)
    chosen = subset.Subsetter(options)
    chosen.populate(unicodes=[c for c in font.getBestCmap() if 0x2000 <= c < 0x1F000 or c in (0xA9, 0xAE)])
    chosen.subset(font)
    font.save(out)


if __name__ == "__main__":
    {"names": names, "color": color, "signs": signs}[sys.argv[1]](*sys.argv[2:])
