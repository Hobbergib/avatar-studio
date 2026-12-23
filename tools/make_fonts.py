#!/usr/bin/env python3
"""Makes the three fonts in assets/ from Inter's variable font.

Only needed to change the font. Needs fontTools and the file
https://github.com/google/fonts/blob/main/ofl/inter/Inter%5Bopsz%2Cwght%5D.ttf
  tools/make_fonts.py "Inter[opsz,wght].ttf" assets
"""
import sys

from fontTools import subset
from fontTools.ttLib import TTFont
from fontTools.varLib import instancer

# file, weight, optical size, height of a small x as part of the line height
FONTS = (("title", 700, 28, 0.435), ("text", 400, 18, 0.40), ("text-bold", 600, 18, 0.40))

for name, weight, size, x_height in FONTS:
    font = instancer.instantiateVariableFont(TTFont(sys.argv[1]), {"wght": weight, "opsz": size})
    options = subset.Options()
    options.layout_features = ["kern"]
    options.hinting = False
    options.notdef_outline = True  # the box for missing characters
    options.name_IDs = ["*"]
    cut = subset.Subsetter(options)
    cut.populate(unicodes=[c for c in font.getBestCmap() if c < 0x250 or 0x2000 <= c < 0x2700])
    cut.subset(font)
    # The app sizes text by line height, so this sets how large the letters are.
    height = round(font["OS/2"].sxHeight / x_height)
    line = font["hhea"]
    line.ascent = round(height * 0.78)
    line.descent = line.ascent - height
    line.lineGap = 0
    font.save(f"{sys.argv[2]}/{name}.ttf")
