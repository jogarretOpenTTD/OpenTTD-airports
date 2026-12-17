"""Build airports_fork.grf: extra sprites for the OpenTTD airports fork.

Sprites (order matters, see SPR_MODAIRPORT_* in table/sprites.h):
  0-3   taxiway centre line, half tile towards NE, SE, SW, NW
  4-7   hold-short marking near the NE, SE, SW, NW edge
  8-9   tyre marks on a runway along X, along Y
  10-13 terminal building, 4 views          (OpenGFX+ Airports as Objects, GPL v2)
  14-17 jet bridge, 4 positions              (OpenGFX+ Airports as Objects, GPL v2)
  18-21 control tower, 4 views               (OpenGFX+ Airports as Objects, GPL v2)
  22-37 concourse building, + mask of joined neighbours (1 NE, 2 SE, 4 SW, 8 NW)
  38    cargo stand markings
  39-42 hangar (Fake Airport Objects), door facing SE, SW, NW, NE
  43    control tower (Fake Airport Objects)
  44-45 cargo terminal building (Fake Airport Objects), front along X, Y
  46-51 service vehicles (Fake Airport Objects): fuel truck X/Y, baggage train X/Y, catering X/Y
  52-53 runway threshold stripes (Fake Airport Objects), runway along X, Y
  54-55 pushback tug (Fake Airport Objects), along X, Y

Usage: python3 make_airports_grf.py <aao_sprites.pkl> <palettes.h> <out.grf> <fao_sprites.pkl>
(fao_sprites.pkl: grf1sheet.py run on Fake Airport Objects 0.1, with its pickle output.)
"""
import pickle
import re
import struct
import sys

aao_path, pal_path, out_path, fao_path = sys.argv[1:5]
aao = pickle.load(open(aao_path, 'rb'))
fao = {e[0]: e[1:] for e in pickle.load(open(fao_path, 'rb'))}
pal_src = open(pal_path).read()
start = pal_src.index('static const Palette _palette')
pal = [(0, 0, 0)] + [tuple(map(int, m)) for m in re.findall(r'M\(\s*(\d+),\s*(\d+),\s*(\d+)\)', pal_src[start:])][:255]


def nearest(rgb, lo=1, hi=215):
    """Nearest non-animated palette index to an RGB colour."""
    best, bi = None, 0
    for i in range(lo, hi):
        d = sum((a - b) ** 2 for a, b in zip(pal[i], rgb))
        if best is None or d < best:
            best, bi = d, i
    return bi


YELLOW = nearest((252, 208, 24))
TYRE = nearest((44, 44, 44))
TYRE2 = nearest((64, 64, 64))

W, H, XO, YO = 64, 31, -31, 0  # flat ground tile at normal zoom


def blank():
    return bytearray(W * H)


def plot(buf, u, v, colour, thick=1):
    """Plot tile-local point (u along X 0..16, v along Y 0..16)."""
    px = int(round(31 + 2 * (v - u)))
    py = int(round(u + v))
    for dx in range(thick):
        x, y = px + dx, py
        if 0 <= x < W and 0 <= y < H:
            buf[y * W + x] = colour


def line(buf, u0, v0, u1, v1, colour, thick=2):
    n = int(max(abs(u1 - u0), abs(v1 - v0)) * 8) + 1
    for i in range(n + 1):
        t = i / n
        plot(buf, u0 + (u1 - u0) * t, v0 + (v1 - v0) * t, colour, thick)


sprites = []  # (w, h, xo, yo, data)

# 0-3 taxiway half centre lines from the centre to the middle of each edge.
for (ue, ve) in [(0, 8), (8, 16), (16, 8), (8, 0)]:  # NE, SE, SW, NW edge midpoints
    b = blank()
    line(b, 8, 8, ue, ve, YELLOW)
    sprites.append((W, H, XO, YO, bytes(b)))

# 4-7 hold-short bars across the taxiway, close to an edge (two solid lines).
for edge in ['NE', 'SE', 'SW', 'NW']:
    b = blank()
    for off in (1.6, 3.0):
        if edge == 'NE':
            line(b, off, 4, off, 12, YELLOW)
        elif edge == 'SW':
            line(b, 16 - off, 4, 16 - off, 12, YELLOW)
        elif edge == 'NW':
            line(b, 4, off, 12, off, YELLOW)
        else:
            line(b, 4, 16 - off, 12, 16 - off, YELLOW)
    sprites.append((W, H, XO, YO, bytes(b)))

# 8-9 tyre marks: worn rubber along the main-gear tracks, along X and along Y.
import random
random.seed(7)
TYRE3 = nearest((32, 32, 32))
for axis in ('X', 'Y'):
    b = blank()
    for track in (5.6, 6.6, 9.4, 10.4):
        s = random.uniform(0, 1.5)
        while s < 16:
            ln = random.uniform(2.5, 6.0)
            colour = random.choice([TYRE, TYRE2, TYRE3])
            j = random.uniform(-0.25, 0.25)
            if axis == 'X':
                line(b, s, track + j, min(16, s + ln), track - j, colour, 2)
            else:
                line(b, track + j, s, track - j, min(16, s + ln), colour, 2)
            s += ln + random.uniform(0.2, 1.2)
    sprites.append((W, H, XO, YO, bytes(b)))

# 10-21 buildings from OpenGFX+ Airports as Objects (GPL v2, by zooks).
for idx in [1, 2, 3, 4, 30, 31, 32, 33, 72, 73, 74, 75]:
    sprites.append(aao[idx])


# 22-37 concourse: one continuous glass building; + neighbour mask (1 NE, 2 SE, 4 SW, 8 NW) leaves out
# the roof trim on joined edges, so dragged-out concourses read as one long building.
from PIL import Image, ImageDraw
GLASS = nearest((96, 148, 196))
GLASS_DARK = nearest((56, 100, 152))
FRAME = nearest((228, 228, 228))
FRAME_DARK = nearest((168, 168, 168))
ROOF = nearest((150, 152, 150))
ROOF_LIGHT = nearest((182, 184, 182))
CC_LIGHT, CC_DARK = 202, 199  # company colour range (recoloured in game)
BH = 20  # building height in pixels
for mask in range(16):
    img = Image.new('P', (64, 32 + BH + 1), 0)
    d = ImageDraw.Draw(img)
    T, R, B, L = (31.5, 0), (63.5, 16), (31.5, 32), (-0.5, 16)
    def dn(p, k=BH):
        return (p[0], p[1] + k)
    # Front faces: SW face (left) and SE face (right).
    d.polygon([L, B, dn(B), dn(L)], fill=GLASS_DARK)
    d.polygon([B, R, dn(R), dn(B)], fill=GLASS)
    # Window frames: horizontal floor lines and vertical mullions.
    for k in (0, 7, 14, BH):
        d.line([dn(L, k), dn(B, k)], fill=FRAME_DARK)
        d.line([dn(B, k), dn(R, k)], fill=FRAME)
    for i in range(0, 33, 4):
        x = i
        d.line([(x, 16 + x / 2), (x, 16 + x / 2 + BH)], fill=FRAME_DARK)
        d.line([(32 + i, 32 - i / 2), (32 + i, 32 - i / 2 + BH)], fill=FRAME)
    # Roof.
    d.polygon([T, R, B, L], fill=ROOF)
    # (No per-tile roof pattern: neighbouring pieces must read as one roof.)
    # Company-coloured trim on the edges that aren't joined to another concourse piece.
    edges = {1: (T, R), 2: (R, B), 4: (B, L), 8: (L, T)}  # NE, SE, SW, NW
    for bit, (a, b) in edges.items():
        if not mask & bit:
            d.line([a, b], fill=CC_LIGHT, width=2)
            if bit in (2, 4):
                d.line([dn(a, 1), dn(b, 1)], fill=CC_DARK)
    data = bytes(img.tobytes())
    sprites.append((64, 32 + BH + 1, -31, -BH, data))

# 38 cargo stand markings: an orange box outline with a hatched centre (overlay on a stand).
ORANGE = nearest((228, 128, 24))
b = blank()
for a, c in ((2.5, 13.5),):
    line(b, a, a, a, c, ORANGE); line(b, a, c, c, c, ORANGE)
    line(b, c, c, c, a, ORANGE); line(b, c, a, a, a, ORANGE)
for k in range(5, 12, 2):
    line(b, k, 5, 5, k, ORANGE, 1)
    line(b, 11, 16 - k, 16 - k, 11, ORANGE, 1)
sprites.append((W, H, XO, YO, bytes(b)))

# 39-42 hangar from Fake Airport Objects (GPL v2+, by Quast65), door facing SE, SW, NW, NE.
for idx in [3852, 3853, 3854, 3855]:
    sprites.append(fao[idx])

# 43 control tower, 44-45 cargo terminal building (front along X, Y), also from Fake Airport Objects.
for idx in [3353, 3656, 3657]:
    sprites.append(fao[idx])


def crop(e):
    """Cut a small object out of a full-tile sprite, keeping its position via the offsets."""
    w, h, xo, yo, raw = e
    xs = [k % w for k, b in enumerate(raw) if b]
    ys = [k // w for k, b in enumerate(raw) if b]
    x0, x1, y0, y1 = min(xs), max(xs), min(ys), max(ys)
    nw, nh = x1 - x0 + 1, y1 - y0 + 1
    data = bytes(raw[(y0 + y) * w + x0 + x] for y in range(nh) for x in range(nw))
    return (nw, nh, xo + x0, yo + y0, data)


# 46-51 airport service vehicles from Fake Airport Objects: fuel truck, baggage train, catering truck;
# each driving along X, then along Y. Positioned as in their tile; the game moves them around.
for idx in [2252, 2253, 2352, 2353, 2452, 2453]:
    sprites.append(crop(fao[idx]))

# 52-53 runway threshold stripes from Fake Airport Objects, runway along X, Y.
for idx in [54, 55]:
    sprites.append(fao[idx])

# 54-55 pushback tug from Fake Airport Objects, along X, Y.
for idx in [2552, 2553]:
    sprites.append(crop(fao[idx]))


def compress(data):
    """TTD sprite compression using literal runs only (always valid)."""
    out = bytearray()
    i = 0
    while i < len(data):
        n = min(127, len(data) - i)
        out.append(n)
        out += data[i:i + n]
        i += n
    return bytes(out)


MAGIC = b'\x00\x00GRF\x82\x0d\x0a\x1a\x0a'
sec1 = bytearray()
for i in range(len(sprites)):
    sec1 += struct.pack('<IBI', 4, 0xFD, i + 1)
sec1 += struct.pack('<I', 0)

sec2 = bytearray()
for i, (w, h, xo, yo, data) in enumerate(sprites):
    body = struct.pack('<BBHHhh', 0x04, 0, h, w, xo, yo) + compress(data)
    sec2 += struct.pack('<II', i + 1, len(body)) + body
sec2 += struct.pack('<I', 0)

with open(out_path, 'wb') as f:
    f.write(MAGIC)
    f.write(struct.pack('<I', 1 + len(sec1)))
    f.write(b'\x00')
    f.write(sec1)
    f.write(sec2)
print(f'{len(sprites)} sprites, yellow={YELLOW} tyre={TYRE}/{TYRE2}, {out_path}')
