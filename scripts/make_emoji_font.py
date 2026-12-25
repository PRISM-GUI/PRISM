"""Makes assets/fonts/NotoEmoji-Regular.ttf: the regular weight of Google's variable Noto Emoji (one colour, OFL), with the line
metrics of Noto Sans, so that emoji stand on the line of the text around, and without letters and digits.

    uv run --no-project --with fonttools python scripts/make_emoji_font.py 'NotoEmoji[wght].ttf' assets/fonts/NotoSans-Regular.ttf OUT.ttf

The variable font: https://github.com/google/fonts/tree/main/ofl/notoemoji"""

import sys

from fontTools.ttLib import TTFont
from fontTools.varLib.instancer import instantiateVariableFont

emoji, sans = instantiateVariableFont(TTFont(sys.argv[1]), {"wght": 400}), TTFont(sys.argv[2])
scale = emoji["head"].unitsPerEm / sans["head"].unitsPerEm
up, down = round(sans["hhea"].ascent * scale), round(sans["hhea"].descent * scale)
lines, os2 = emoji["hhea"], emoji["OS/2"]
lines.ascent, lines.descent, lines.lineGap = up, down, 0
os2.sTypoAscender, os2.sTypoDescender, os2.sTypoLineGap, os2.usWinAscent, os2.usWinDescent = up, down, 0, up, -down
for table in emoji["cmap"].tables:
    if table.format != 14:  # that of the variation selectors
        for letter in [c for c in table.cmap if c < 0x2000 and c not in (0xA9, 0xAE)]:
            del table.cmap[letter]
emoji.save(sys.argv[3])
