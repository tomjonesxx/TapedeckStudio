"""Draws the ready screen's two halves (designs/ready-screen-simple.html, no. 2) as src/halves_art.h/.cpp for the Pico:
5 pictures, from Recordings chosen to Samples chosen. They have their own colours, which borrow the cassette's
places in the palette while the ready screen shows. usage: halves_art.py [preview.png]"""
import os, re, sys
from PIL import Image, ImageDraw, ImageFont
X = 6; W, H = 320, 163; OUT = os.path.join(os.path.dirname(os.path.abspath(__file__)), '../pico-panel-test/src/')
PAPER, INK, RED, ORANGE, YELLOW, TEAL, GREY = '#efe9dc', '#26262b', '#d63b2f', '#ee7a2b', '#f5b933', '#2f8f8a', '#55555d'
rgb = lambda h: tuple(int(h[i:i + 2], 16) for i in (1, 3, 5))
head = open(OUT + 'cassette_art.h').read(); num = lambda k: int(re.search(rf'\b{k} = (\d+)', head)[1])
first, count = num('TAPE_ON'), num('FAINT') - num('TAPE_ON')          # places the lettering doesn't need
def tape(d, x, y, k):
    r = lambda a, b, w, h, q, c: d.rounded_rectangle([(x + a * k) * X, (y + b * k) * X, (x + (a + w) * k) * X, (y + (b + h) * k) * X], q * k * X, fill=c)
    r(0, 0, 110, 70, 6, INK); r(5, 5, 100, 48, 4, PAPER)
    for i, c in enumerate((RED, ORANGE, YELLOW, TEAL)): r(5, 17 + i * 7, 100, 7, 0, c)
    r(20, 18, 70, 26, 13, INK); r(45, 23, 20, 16, 2, '#000000'); r(45, 23, 8, 16, 0, '#74452b')
    import math
    for hx in (33, 77):
        dot = lambda q, c: d.ellipse([(x + (hx - q) * k) * X, (y + (31 - q) * k) * X, (x + (hx + q) * k) * X, (y + (31 + q) * k) * X], fill=c)
        dot(10, PAPER); dot(6.2, INK)
        for t in range(6):
            a = t * math.pi / 3; u, v = (math.sin(a), -math.cos(a)), (math.cos(a), math.sin(a))
            d.polygon([((x + (hx + u[0] * o + v[0] * w) * k) * X, (y + (31 + u[1] * o + v[1] * w) * k) * X) for o, w in ((3.4, -1), (6.6, -1), (6.6, 1), (3.4, 1))], fill=PAPER)
    d.polygon([((x + a * k) * X, (y + b * k) * X) for a, b in ((26, 70), (31, 57), (79, 57), (84, 70))], fill=GREY)
def pads(d, x, y, k):
    r = lambda a, b, w, h, q, c: d.rounded_rectangle([(x + a * k) * X, (y + b * k) * X, (x + (a + w) * k) * X, (y + (b + h) * k) * X], q * k * X, fill=c)
    r(0, 0, 110, 70, 6, INK)
    for p in range(8): r(7 + p % 4 * 24.7, 8 + p // 4 * 28.5, 21.5, 25, 3.5, (RED, ORANGE, YELLOW, TEAL)[p % 4] if p in (0, 1, 3, 4, 6) else GREY)
def picture(e):                                  # e: 0 = Recordings chosen, 1 = Samples
    im = Image.new('RGB', (W * X, H * X), RED); d = ImageDraw.Draw(im); cut = 184 - e * 48
    d.rectangle([cut * X, 0, W * X, H * X], fill=TEAL)
    for i, f in enumerate((1 - e, e)):
        x0, w = (cut, W - cut) if i else (0, cut); cx = x0 + w / 2; z = 88 + f * 46
        (pads if i else tape)(d, cx - z / 2, 106 - z * .32 - 49, z / 110)
        d.text((cx * X, (178 - 49) * X), 'Samples' if i else 'Recordings', font=ImageFont.truetype('/System/Library/Fonts/MarkerFelt.ttc', round((19 + f * 7) * X), index=0), fill=PAPER, anchor='ms')
        if f > .5: over = Image.new('RGB', im.size, PAPER); m = Image.new('L', im.size, 0); ImageDraw.Draw(m).rounded_rectangle([(cx - 24) * X, 140 * X, (cx + 24) * X, 144 * X], 2 * X, fill=round((f - .5) * 510)); im.paste(over, (0, 0), m); d = ImageDraw.Draw(im)
        if f < 1: m = Image.new('L', im.size, 0); ImageDraw.Draw(m).rectangle([x0 * X, 0, (x0 + w) * X - 1, H * X], fill=round(87 * (1 - f))); im.paste(Image.new('RGB', im.size, INK), (0, 0), m); d = ImageDraw.Draw(im)
    return im.resize((W, H), Image.BOX)
pics = [picture(e) for e in (0, .2, .5, .8, 1)]
sheet = Image.new('RGB', (W, H * len(pics)));  [sheet.paste(p, (0, i * H)) for i, p in enumerate(pics)]
q = sheet.quantize(count, method=Image.Quantize.MEDIANCUT, kmeans=6, dither=Image.Dither.NONE); pal = q.getpalette()[:count * 3]; pal += [0] * (count * 3 - len(pal))
c565 = [(pal[i] >> 3) << 11 | (pal[i + 1] >> 2) << 5 | pal[i + 2] >> 3 for i in range(0, count * 3, 3)]; px = [first + v for v in q.getdata()]
note = '// Made by tools/halves_art.py. Change that, not this.\n'
open(OUT + 'halves_art.h', 'w').write(note + f'#pragma once\n#include <stdint.h>\n\nnamespace halves {{\n\nconstexpr int HEIGHT = {H}, PICTURES = {len(pics)}, FIRST = {first}, SHADES = {count};\nextern const uint16_t palette[SHADES];\nextern const uint8_t pictures[PICTURES][320 * HEIGHT];\n\n}}\n')
rows = lambda v: '\n'.join(','.join(map(str, v[i:i + 40])) + ',' for i in range(0, len(v), 40))
open(OUT + 'halves_art.cpp', 'w').write(note + '#include "halves_art.h"\n\nnamespace halves {\n\nconst uint16_t palette[SHADES] = {\n' + rows(c565) + '\n};\nconst uint8_t pictures[PICTURES][320 * HEIGHT] = {\n' + ''.join('{' + rows(px[i * W * H:(i + 1) * W * H]) + '},\n' for i in range(len(pics))) + '};\n\n}\n')
if len(sys.argv) > 1: q.convert('RGB').save(sys.argv[1])
print(count, 'colours,', len(px) // 1024, 'KB')
