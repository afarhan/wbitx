#!/usr/bin/env python3
# make_big_font.py — the home page's large font, font_big.c, drawn from a
# TrueType font at one size and cut to one bit a dot. The author's of
# 2026-12-06: the main font blown up three times was blocky. Capitals,
# figures and the few marks a channel or a callsign has: # - / ?
#
#     tools/make_big_font.py FONT.ttf CAP_HEIGHT > wifitalkie/font_big.c
import sys
from PIL import Image, ImageDraw, ImageFont

CHARS = " #-/?0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZ"
path, cap = sys.argv[1], int(sys.argv[2])

assert cap + 1 <= 32, "a column is 32 bits"

# the size at which a capital H is cap dots high
size = cap
while True:
    font = ImageFont.truetype(path, size)
    box = font.getbbox("H")
    if box[3] - box[1] >= cap:
        break
    size += 1
top = font.getbbox("H")[1]
rows = cap + 1   # the ? and / may reach a dot past the capitals

glyphs = []
widest = 0
for c in CHARS:
    advance = round(font.getlength(c))
    image = Image.new("L", (advance + 8, size * 2), 0)
    ImageDraw.Draw(image).text((4, -top), c, font=font, fill=255)
    columns = []
    for x in range(image.width):
        bits = 0
        for y in range(rows):
            if image.getpixel((x, y)) >= 128:
                bits |= 1 << y
        columns.append(bits)
    drawn = [i for i, bits in enumerate(columns) if bits]
    if not drawn:
        glyphs.append((c, advance, 0, []))
        continue
    first, last = drawn[0], drawn[-1]
    left = max(0, first - 4)
    glyphs.append((c, advance, left, columns[first:last + 1]))
    widest = max(widest, last - first + 1)

name = font.getname()
print("// SPDX-License-Identifier: GPL-3.0-or-later")
print("// Copyright (C) 2026 Ashhar Farhan")
print("//")
print("// font_big.c — made by tools/make_big_font.py from %s %s;" % name)
print("// do not edit. Its capitals are %d dots high. The font is under the SIL" % cap)
print("// Open Font License, which allows its use and copying in this form.")
print("//")
print("// Each letter is its columns, left to right, the lowest bit the top row.")
print()
print('#include "font_big.h"')
print()
assert widest <= 32, "FONT_BIG_COLUMNS"
print("static const struct big_glyph glyphs[] = {")
for c, advance, left, columns in glyphs:
    body = ", ".join("0x%07x" % bits for bits in columns) or "0"
    print("\t{'%s', %d, %d, %d, {%s}}," % (c if c != "'" else "\\'", advance, left, len(columns), body))
print("};")
print()
print("// 1 if the font has c itself: its capitals, figures and marks")
print("int font_big_has(char c) {")
print("\tunsigned i;")
print()
print("\tfor (i = 0; i < sizeof(glyphs) / sizeof(glyphs[0]); i++)")
print("\t\tif (glyphs[i].c == c)")
print("\t\t\treturn 1;")
print("\treturn 0;")
print("}")
print()
print("const struct big_glyph *font_big_glyph(char c) {")
print("\tunsigned i;")
print()
print("\tif (c >= 'a' && c <= 'z')")
print("\t\tc = (char)(c - 'a' + 'A');")
print("\tfor (i = 0; i < sizeof(glyphs) / sizeof(glyphs[0]); i++)")
print("\t\tif (glyphs[i].c == c)")
print("\t\t\treturn &glyphs[i];")
print("\treturn &glyphs[0];")
print("}")
