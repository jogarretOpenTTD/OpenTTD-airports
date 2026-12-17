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
  56-67 jet bridges, shortened: pulled in / half out / docked, each NE, SE, SW, NW (OpenGFX+ Airports as Objects)
  68-69 apron bus, along X, Y
  70    plain asphalt (taxiways)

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


# 22-37 concourse: one continuous building with a concrete ground floor, a glass upper floor with
# mullions, a white fascia with a company-coloured stripe, and a roof with a skylight ridge and plant.
# + neighbour mask (1 NE, 2 SE, 4 SW, 8 NW): joined edges get no parapet and the skylight runs through,
# so dragged-out concourses read as one long building.
from PIL import Image, ImageDraw
_pal_cache = {}


def to_index(rgb):
    if rgb not in _pal_cache:
        _pal_cache[rgb] = nearest(rgb)
    return _pal_cache[rgb]


def shade(c, f):
    return tuple(max(0, min(255, int(round(x * f)))) for x in c)


CC_LIGHT, CC_DARK = 202, 199  # company colour range (recoloured in game)
BH = 22  # building height in pixels
GF = 6   # ground floor height
FASCIA = 3
CONCRETE = (196, 192, 182)
GLASS_TOP, GLASS_BOT = (132, 178, 214), (64, 108, 156)
MULLION = (176, 196, 212)
FASCIA_C = (236, 236, 232)
ROOF_C = (168, 170, 166)
PARAPET = (210, 210, 206)
SKY = (110, 160, 200)
PLANT = (124, 126, 122)


def iso(u, v, h):
    """Tile-local (u along X 0..16, v along Y 0..16) at height h (pixels above the ground) -> image xy."""
    return (31.5 + 2 * (v - u), u + v + BH - h)


for mask in range(16):
    W2, H2 = 64, 32 + BH + 1
    rgb = Image.new('RGB', (W2, H2), (0, 0, 0))
    alpha = Image.new('L', (W2, H2), 0)
    d, a = ImageDraw.Draw(rgb), ImageDraw.Draw(alpha)
    cc = {}  # pixels to recolour with company colour

    def poly(pts, colour):
        d.polygon(pts, fill=colour)
        a.polygon(pts, fill=255)

    # Walls: SW face (left, u=16 side... the face from L to B is the v=16 edge) and SE face (u=16 edge).
    # Left face: points along v from 0..16 at u=16? Use the visible faces: v=16 (SW) and u=16 (SE)? In this
    # projection L=(0,16)->(u=16,v=0)... keep it simple: left face spans iso(16,0)->iso(16,16), right face iso(16,16)->iso(0,16).
    for face, (p, q), light in (('left', ((16, 0), (16, 16)), 0.82), ('right', ((16, 16), (0, 16)), 1.0)):
        # Ground floor.
        poly([iso(*p, 0), iso(*q, 0), iso(*q, GF), iso(*p, GF)], shade(CONCRETE, light))
        # Glass, with a vertical gradient.
        for h in range(GF, BH - FASCIA):
            t = (h - GF) / max(1, BH - FASCIA - GF - 1)
            c = tuple(int(GLASS_BOT[k] + (GLASS_TOP[k] - GLASS_BOT[k]) * t) for k in range(3))
            poly([iso(*p, h), iso(*q, h), iso(*q, h + 1), iso(*p, h + 1)], shade(c, light))
        # Fascia.
        poly([iso(*p, BH - FASCIA), iso(*q, BH - FASCIA), iso(*q, BH), iso(*p, BH)], shade(FASCIA_C, light))
        # Mullions and a transom.
        for k in range(1, 6):
            f = k / 6
            m = (p[0] + (q[0] - p[0]) * f, p[1] + (q[1] - p[1]) * f)
            d.line([iso(*m, GF), iso(*m, BH - FASCIA - 1)], fill=shade(MULLION, light))
        d.line([iso(*p, GF + 7), iso(*q, GF + 7)], fill=shade(MULLION, light * 0.95))
        # Doors / windows in the ground floor.
        for k in (1, 4):
            f0, f1 = k / 6, (k + 0.8) / 6
            m0 = (p[0] + (q[0] - p[0]) * f0, p[1] + (q[1] - p[1]) * f0)
            m1 = (p[0] + (q[0] - p[0]) * f1, p[1] + (q[1] - p[1]) * f1)
            poly([iso(*m0, 1), iso(*m1, 1), iso(*m1, 4), iso(*m0, 4)], shade((70, 74, 80), light))
        # Company-coloured stripe under the fascia.
        cc[face] = (p, q)
    # Roof.
    poly([iso(0, 0, BH), iso(16, 0, BH), iso(16, 16, BH), iso(0, 16, BH)], ROOF_C)
    # Parapet on unjoined edges: NE edge u=0, SE edge v=16, SW edge u=16, NW edge v=0.
    edges = {1: ((0, 0), (0, 16)), 2: ((0, 16), (16, 16)), 4: ((16, 16), (16, 0)), 8: ((16, 0), (0, 0))}
    for bit, (p, q) in edges.items():
        if not mask & bit:
            d.line([iso(*p, BH), iso(*q, BH)], fill=PARAPET)
    # Skylight ridge along the building's long axis (the axis of its joined neighbours; along Y by default).
    along_x = bool(mask & 5) and not (mask & 10)
    if along_x:
        poly([iso(0, 6.5, BH), iso(16, 6.5, BH), iso(16, 9.5, BH), iso(0, 9.5, BH)], SKY)
        d.line([iso(0, 8, BH), iso(16, 8, BH)], fill=shade(SKY, 1.25))
    else:
        poly([iso(6.5, 0, BH), iso(9.5, 0, BH), iso(9.5, 16, BH), iso(6.5, 16, BH)], SKY)
        d.line([iso(8, 0, BH), iso(8, 16, BH)], fill=shade(SKY, 1.25))
    # A small rooftop plant box away from the skylight.
    bu, bv = (11, 3) if not along_x else (3, 11)
    s, hh = 3, 3
    poly([iso(bu + s, bv, BH), iso(bu + s, bv + s, BH), iso(bu + s, bv + s, BH + hh), iso(bu + s, bv, BH + hh)], shade(PLANT, 0.85))
    poly([iso(bu + s, bv + s, BH), iso(bu, bv + s, BH), iso(bu, bv + s, BH + hh), iso(bu + s, bv + s, BH + hh)], PLANT)
    poly([iso(bu, bv, BH + hh), iso(bu + s, bv, BH + hh), iso(bu + s, bv + s, BH + hh), iso(bu, bv + s, BH + hh)], shade(PLANT, 1.3))

    data = bytearray(W2 * H2)
    px, al = rgb.load(), alpha.load()
    for y in range(H2):
        for x in range(W2):
            if al[x, y] > 127:
                data[y * W2 + x] = to_index(px[x, y])
    # Company stripe one pixel under the fascia.
    for face, (p, q) in cc.items():
        x0, y0 = iso(*p, BH - FASCIA)
        x1, y1 = iso(*q, BH - FASCIA)
        n = int(abs(x1 - x0)) + 1
        for i in range(n + 1):
            t = i / n
            x, y = int(x0 + (x1 - x0) * t), int(round(y0 + (y1 - y0) * t))
            if 0 <= x < W2 and 0 <= y < H2 and data[y * W2 + x]:
                data[y * W2 + x] = CC_LIGHT if face == 'right' else CC_DARK
    sprites.append((W2, H2, -31, -BH, bytes(data)))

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


def cut_jetway(e, vec, keep):
    """Shorten a jet bridge: keep the part within 'keep' (0..1) of its length from the building end,
    the end furthest along screen direction 'vec'."""
    w, h, xo, yo, raw = e
    px = [(k % w, k // w) for k, b in enumerate(raw) if b]
    proj = [x * vec[0] + y * vec[1] for x, y in px]
    hi, lo = max(proj), min(proj)
    limit = hi - (hi - lo) * keep
    data = bytearray(raw)
    for (x, y), p in zip(px, proj):
        if p < limit:
            data[y * w + x] = 0
    return (w, h, xo, yo, bytes(data))


# 56-67 jet bridges from OpenGFX+ Airports as Objects, shortened: pulled in, half out, docked at the
# aircraft's door; each for a terminal towards NE, SE, SW, NW of the gate.
JET_VECS = [(2, -1), (2, 1), (-2, 1), (-2, -1)]
for keep in [0.22, 0.38, 0.52]:
    for k, idx in enumerate([30, 31, 32, 33]):
        sprites.append(cut_jetway(aao[idx], JET_VECS[k], keep))


def iso_box(lx, ly, lz, cx, cy, top, left, right, stripe=None):
    """Draw a box of lx * ly * lz world units centred on world (cx, cy), as a sprite placed like a
    tile sprite (offsets from the tile's north corner). Faces: top, south-west (left), south-east (right)."""
    from PIL import Image, ImageDraw
    def scr(x, y, z):
        return (2 * (y - x) + 40, (x + y) - z + 40)
    x0, y0 = cx - lx / 2, cy - ly / 2
    x1, y1 = x0 + lx, y0 + ly
    img = Image.new('P', (96, 96), 0)
    d = ImageDraw.Draw(img)
    d.polygon([scr(x1, y0, 0), scr(x1, y1, 0), scr(x1, y1, lz), scr(x1, y0, lz)], fill=left)    # SW face (x = x1)
    d.polygon([scr(x0, y1, 0), scr(x1, y1, 0), scr(x1, y1, lz), scr(x0, y1, lz)], fill=right)   # SE face (y = y1)
    d.polygon([scr(x0, y0, lz), scr(x1, y0, lz), scr(x1, y1, lz), scr(x0, y1, lz)], fill=top)
    if stripe is not None:
        d.line([scr(x1, y0 + 0.5, lz * 0.6), scr(x1, y1 - 0.5, lz * 0.6)], fill=stripe)
        d.line([scr(x0 + 0.5, y1, lz * 0.6), scr(x1 - 0.5, y1, lz * 0.6)], fill=stripe)
    raw = img.tobytes()
    xs = [k % 96 for k, b in enumerate(raw) if b]
    ys = [k // 96 for k, b in enumerate(raw) if b]
    bx0, bx1, by0, by1 = min(xs), max(xs), min(ys), max(ys)
    w, h = bx1 - bx0 + 1, by1 - by0 + 1
    data = bytes(raw[(by0 + y) * 96 + bx0 + x] for y in range(h) for x in range(w))
    return (w, h, bx0 - 40, by0 - 40, data)


# 68-69 apron bus to remote stands, driving along X, Y: white with blue windows. Centred on world (8, 8).
WHITE, GREY_SIDE, BLUE = nearest((236, 236, 236)), nearest((176, 176, 184)), nearest((72, 108, 168))
sprites.append(iso_box(8, 3, 4, 8, 8, WHITE, GREY_SIDE, WHITE, BLUE))
sprites.append(iso_box(3, 8, 4, 8, 8, WHITE, WHITE, GREY_SIDE, BLUE))

# 70 plain asphalt for taxiways, matching the runways: dark grey with a little grain.
ASPH = [nearest((92, 92, 92)), nearest((100, 100, 100)), nearest((84, 84, 88))]
b = blank()
import random
rnd = random.Random(7)
for y in range(H):
    for x in range(W):
        if abs(x - 31.5) / 2 + abs(y - 15) <= 15.75:
            b[y * W + x] = ASPH[0] if rnd.random() < 0.7 else ASPH[rnd.randrange(1, 3)]
sprites.append((W, H, XO, YO, bytes(b)))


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
