#!/usr/bin/env python3
"""Makes SuccessorMono-{Regular,Bold}.ttf, the stand-in for Consolas (needs fonttools; the results are committed).

SUCCESSOR's whole interface uses Consolas, which macOS and Wine don't have and which may not be redistributed.
Noto Sans Mono (SIL OFL) with a slightly larger em has the same advance width and nearly the same letter height,
so together with Consolas' line metrics the layout stays as on Windows.

usage: make-font.py NotoSansMono[wdth,wght].ttf   (github.com/google/fonts, ofl/notosansmono)
"""
import os, sys
from fontTools.subset import Options, Subsetter
from fontTools.ttLib import TTFont
from fontTools.varLib.instancer import instantiateVariableFont

FAMILY = "Successor Mono"
EM = 1091                                        # advance 600 / 1091 = 0.550, Consolas: 1126 / 2048 = 0.550
ASCENT, DESCENT = round(EM * 1884 / 2048), round(EM * 514 / 2048)   # Consolas' Windows line metrics
KEEP = [*range(0x20, 0x530), *range(0x2000, 0x2070), *range(0x20a0, 0x20c0), *range(0x2100, 0x2400), *range(0x2500, 0x2600)]

for style, weight in (("Regular", 400), ("Bold", 700)):
    font = instantiateVariableFont(TTFont(sys.argv[1]), {"wdth": 100, "wght": weight})
    options = Options()
    options.hinting, options.name_IDs, options.notdef_outline = True, ["*"], True
    options.layout_features = []                 # GDI doesn't use them
    subsetter = Subsetter(options)
    subsetter.populate(unicodes=KEEP)
    subsetter.subset(font)

    font["head"].unitsPerEm = EM
    os2, hhea = font["OS/2"], font["hhea"]
    os2.usWinAscent, os2.usWinDescent = ASCENT, DESCENT
    os2.sTypoAscender, os2.sTypoDescender, os2.sTypoLineGap = ASCENT, -DESCENT, 0
    hhea.ascent, hhea.descent, hhea.lineGap = ASCENT, -DESCENT, 0
    os2.xAvgCharWidth, os2.panose.bProportion, font["post"].isFixedPitch = 600, 9, 1
    bold = style == "Bold"
    os2.usWeightClass = weight
    os2.fsSelection = 0x20 if bold else 0x40
    font["head"].macStyle = 1 if bold else 0

    name = font["name"]
    for record in list(name.names):
        if record.nameID in (1, 2, 3, 4, 6, 16, 17, 21, 22, 25):
            name.removeNames(nameID=record.nameID)
    for nid, text in ((1, FAMILY), (2, style), (3, f"{FAMILY} {style} 1.0"), (4, f"{FAMILY} {style}"),
                      (6, f"SuccessorMono-{style}")):
        name.setName(text, nid, 3, 1, 0x409)
    out = os.path.join(os.path.dirname(os.path.abspath(__file__)), f"SuccessorMono-{style}.ttf")
    font.save(out)
    widths = {w for g, (w, _) in font["hmtx"].metrics.items() if w}
    print(out, os.path.getsize(out), "advances:", widths)
