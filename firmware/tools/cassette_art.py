"""Draws the recording screen's cassette and writes it as src/cassette_art.h/.cpp for the Pico.
Colours are numbers into one palette, after the screen's own 13. usage: cassette_art.py [preview.png]"""
import math, os, sys
from PIL import Image, ImageDraw, ImageFont
BASE = 13; X = 8; OUT = os.path.join(os.path.dirname(os.path.abspath(__file__)), '../pico-panel-test/src/')
CREAM, DARK, WINDOW, WHITE, INK, RED = '#efe9dc', '#26262b', '#080808', '#fbf8f0', '#26262b', '#d63b2f'
TAPE, RING, FAINT = '#74452b', '#5a3420', '#cfc7b5'
hexed = lambda h: tuple(int(h[i:i + 2], 16) for i in (1, 3, 5))
to565 = lambda c: (c[0] >> 3) << 11 | (c[1] >> 2) << 5 | c[2] >> 3
mix = lambda a, b, t: tuple(round(p + (q - p) * t) for p, q in zip(hexed(a), hexed(b)))
palette = []
def colour(c):                                   # its number, added if it's new
    v = to565(c)
    if v not in palette: palette.append(v)
    return BASE + palette.index(v)
def ramp(a, b, n):                               # n shades side by side, a to b
    at = BASE + len(palette); palette.extend(to565(mix(a, b, i / (n - 1))) for i in range(n)); return at
ramps = {'INK_ON': ramp(CREAM, INK, 16), 'RED_ON': ramp(CREAM, RED, 16), 'PAPER_ON': ramp(INK, CREAM, 16), 'DIM_ON': ramp(CREAM, '#7d766a', 16), 'TEAL_ON': ramp(CREAM, '#2f8f8a', 16), 'TAPE_ON': ramp(WINDOW, TAPE, 8), 'RING_ON': ramp(TAPE, RING, 4), 'HUB_ON': ramp(DARK, WHITE, 16)}
# the still picture, 320 x 212
im = Image.new('RGB', (320 * X, 212 * X), CREAM); d = ImageDraw.Draw(im); s = lambda *v: [k * X for k in v]
for i, c in enumerate(('#d63b2f', '#ee7a2b', '#f5b933', '#2f8f8a')): d.rectangle((0, (88 + i * 25) * X, 320 * X, (113 + i * 25) * X - 1), fill=c)
d.rounded_rectangle(s(40, 100, 280, 176), 38 * X, fill=DARK); d.rounded_rectangle(s(120, 112, 200, 164), 5 * X, fill=WINDOW)
im = im.resize((320, 212), Image.BOX); still = [colour(p) for p in im.getdata()]; window = colour(hexed(WINDOW))
# one hub, 30 pictures 2 degrees apart: it looks the same every 60. Turning anticlockwise
S = 56; frames = []
for f in range(30):
    h = Image.new('L', (S * X, S * X), 0); d = ImageDraw.Draw(h); c = S * X / 2; r = 28 * X
    d.ellipse((0, 0, S * X - 1, S * X - 1), fill=255); q = r * .62; d.ellipse((c - q, c - q, c + q, c + q), fill=0)
    for k in range(6):
        a = math.radians(k * 60 - f * 2); u, v = (math.sin(a), -math.cos(a)), (math.cos(a), math.sin(a))
        d.polygon([(c + u[0] * o * r + v[0] * w * r, c + u[1] * o * r + v[1] * w * r) for o, w in ((.34, -.1), (.66, -.1), (.66, .1), (.34, .1))], fill=255)
    h = h.resize((S, S), Image.BOX)
    for i, p in enumerate(h.getdata()):
        x, y = i % S - S / 2 + .5, i // S - S / 2 + .5
        frames.append(255 if math.hypot(x, y) > 28.8 else ramps['HUB_ON'] + round(p / 17))
# writing: 16 strengths of ink, two to a byte
fonts, bits = {}, []
def font(name, size, chars):
    f = ImageFont.truetype('/System/Library/Fonts/MarkerFelt.ttc', size, index=0); up, down = f.getmetrics(); g = []
    for ch in map(chr, range(32, 127)):
        if ch not in chars: g.append((0, 0, 0, 0)); continue
        box = f.getbbox(ch); left = min(0, box[0]); w = max(1, box[2] - left); m = Image.new('L', (w, up + down), 0)
        ImageDraw.Draw(m).text((-left, 0), ch, font=f, fill=255); p = [round(v / 17) for v in m.getdata()]; p += [0] * (len(p) % 2)
        g.append((len(bits), w, left, round(f.getlength(ch)))); bits.extend(p[i] | p[i + 1] << 4 for i in range(0, len(p), 2))
    fonts[name] = (up + down, up, max(g[ord(c) - 32][3] for c in '0123456789' if c in chars), g)
every = [chr(i) for i in range(32, 127)]
font('NAME', 24, every); font('ROW', 19, every); font('TIME', 28, every); font('SMALL', 15, every)
assert BASE + len(palette) < 255, len(palette)
flat = {k: colour(hexed(c)) for k, c in dict(PAPER=CREAM, INK=INK, RED='#d63b2f', ORANGE='#ee7a2b', YELLOW='#f5b933', TEAL='#2f8f8a', FAINT=FAINT, PANEL='#e2dac7', GREY='#b0a691', CHOSEN='#c3dbd2').items()}
def array(t, name, v): return f'const {t} {name}[{len(v)}] = {{\n' + '\n'.join(','.join(map(str, v[i:i + 40])) + ',' for i in range(0, len(v), 40)) + '\n};\n'
note = '// Made by tools/cassette_art.py. Change that, not this.\n'
with open(OUT + 'cassette_art.h', 'w') as o:
    o.write(note + '#pragma once\n#include <stdint.h>\n\nnamespace art {\n\n' + f'constexpr int FIRST = {BASE}, SHADES = {len(palette)}, HUB = {S}, FRAMES = 30;\nconstexpr uint8_t CLEAR = 255, WINDOW = {window}, '
            + ', '.join(f'{k} = {v}' for k, v in (flat | ramps if sys.version_info >= (3, 9) else {**flat, **ramps}).items()) + f';\nstruct Glyph {{ uint32_t at; uint8_t w; int8_t left; uint8_t advance; }};\nstruct Font {{ uint8_t height, up, digit; Glyph glyphs[95]; }};\n'
            f'extern const uint16_t palette[];\nextern const uint8_t still[320 * 212], hub[FRAMES * HUB * HUB], bits[];\nextern const Font NAME, TIME, ROW, SMALL;\n\n}}\n')
with open(OUT + 'cassette_art.cpp', 'w') as o:
    o.write(note + '#include "cassette_art.h"\n\nnamespace art {\n\n' + array('uint16_t', 'palette', palette) + array('uint8_t', 'still', still) + array('uint8_t', 'hub', frames) + array('uint8_t', 'bits', bits))
    for k, (h, up, dig, g) in fonts.items(): o.write(f'const Font {k} = {{{h}, {up}, {dig}, {{' + ', '.join('{%d, %d, %d, %d}' % x for x in g) + '}};\n')
    o.write('\n}\n')
print(len(palette), 'colours,', (len(still) + len(frames) + len(bits)) // 1024, 'KB')
