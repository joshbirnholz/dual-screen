#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""The TV remote's two large faces (tv_remote.h), only the characters it shows, in libwup's
font_t format (4-bit glyphs; the same rasterising as libwup tools/mkfont_aa.py). Inter, SIL OFL 1.1.

    python3 wup/companion/make_tv_remote_fonts.py /path/to/wup-homebrew/libwup/fonts   (needs Pillow)"""
import os, sys
from PIL import Image, ImageDraw, ImageFont

FONTS = sys.argv[1]
OUT = os.path.join(os.path.dirname(os.path.abspath(__file__)), 'tv_remote_fonts.h')
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
BRANDS = ['Hisense', 'Insignia', 'LG', 'Roku', 'Samsung', 'Sony', 'TCL', 'Toshiba', 'Vizio']
FACES = [('font_tv_title', 'Inter-SemiBold.ttf', 30, 'TV Remote' + 'Remotes'),
         ('font_tv_label', 'Inter-SemiBold.ttf', 24, '0123456789-OK' + ''.join(BRANDS))]
FIRST, LAST = 32, 126


def face(name, path, size, chars):
    f = ImageFont.truetype(path, size)
    ascent, descent = f.getmetrics()
    glyphs, bits = [], bytearray()
    for c in range(FIRST, LAST + 1):
        ch = chr(c)
        adv4 = int(round(f.getlength(ch) * 4))
        l, t, r, b = f.getbbox(ch, anchor='ls')
        w, h = max(0, r - l), max(0, b - t)
        if ch not in chars: w = h = 0
        off = len(bits)
        if w and h:
            im = Image.new('L', (w, h), 0)
            ImageDraw.Draw(im).text((-l, -t), ch, font=f, fill=255, anchor='ls')
            px = im.load()
            for y in range(h):
                row = [(px[x, y] + 8) // 17 for x in range(w)]
                if w & 1: row.append(0)
                for i in range(0, len(row), 2): bits.append(row[i] << 4 | row[i + 1])
        glyphs.append((off, w, h, l if w else 0, t if h else 0, adv4))
    out = ['static const glyph_t %s_g[%d] = {' % (name, LAST - FIRST + 1)]
    for c, (off, w, h, l, t, adv4) in zip(range(FIRST, LAST + 1), glyphs):
        out.append('  {%d, %d, %d, %d, %d, %d},' % (off, w, h, l, t, adv4))
    out.append('};')
    out.append('static const unsigned char %s_bits[%d] = {' % (name, max(1, len(bits))))
    for i in range(0, len(bits), 32): out.append('  ' + ','.join('%d' % v for v in bits[i:i + 32]) + ',')
    out.append('};')
    out.append('const font_t %s = { %d, %d, %d, %s_g, %s_bits };' % (name, size, ascent, ascent + descent, name, name))
    return out


parts = ['// Inter, SIL OFL 1.1; see ../FONT-LICENSE.txt. Made by make_tv_remote_fonts.py; do not edit.', '#pragma once', '#ifdef FONT_AA_IMPL']
for name, file, size, chars in FACES: parts += face(name, os.path.join(FONTS, file), size, set(chars))
parts.append('#else')
for name, *_ in FACES: parts.append('extern const font_t %s;' % name)
parts.append('#endif')
open(OUT, 'w').write('\n'.join(parts) + '\n')
print(os.path.basename(OUT))
