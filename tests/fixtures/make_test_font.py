#!/usr/bin/env python3
"""Writes test_marks.ttf: a solid box at U+E000 and U+E001 and a low one at U+E002, on a line box as tall as a music
font's. Needs fontTools."""
import os

from fontTools.fontBuilder import FontBuilder
from fontTools.pens.ttGlyphPen import TTGlyphPen


def box(x0, y0, x1, y1):
    pen = TTGlyphPen(None)
    if x1 > x0:
        pen.moveTo((x0, y0))
        pen.lineTo((x0, y1))
        pen.lineTo((x1, y1))
        pen.lineTo((x1, y0))
        pen.closePath()
    return pen.glyph()


font = FontBuilder(1000, isTTF=True)
font.setupGlyphOrder([".notdef", "box", "low"])
font.setupCharacterMap({0xE000: "box", 0xE001: "box", 0xE002: "low"})
font.setupGlyf({".notdef": box(0, 0, 0, 0), "box": box(50, 0, 250, 600), "low": box(50, 0, 250, 200)})
font.setupHorizontalMetrics({".notdef": (300, 0), "box": (300, 50), "low": (300, 50)})
font.setupHorizontalHeader(ascent=1400, descent=-400)
font.setupNameTable({"familyName": "Cellui Test Marks", "styleName": "Regular"})
font.setupOS2(sTypoAscender=1400, sTypoDescender=-400, usWinAscent=1400, usWinDescent=400)
font.setupPost()
font.font["head"].created = font.font["head"].modified = 0
font.font.recalcTimestamp = False
font.save(os.path.join(os.path.dirname(os.path.abspath(__file__)), "test_marks.ttf"))
