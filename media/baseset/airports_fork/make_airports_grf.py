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
  71-74 one-way taxiway arrows pointing NE, SE, SW, NW
  75    landmark: tall control tower with a flared crown (after Los Angeles)
  76    landmark: saucer on crossed arches (after the Los Angeles Theme Building)
  77-92 main terminal building, + mask of joined neighbours (1 NE, 2 SE, 4 SW, 8 NW)
  93    fire station
  94-95 fire truck, along X, Y
  96    de-icing pad markings
  97-98 de-icing truck, along X, Y
  ...   (see the comments at each block below)
  338-341 jet bridge docked at a narrowbody, NE, SE, SW, NW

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


def make_building(mask, terminal=False):
    global BH, GF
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
    if terminal:
        # Main terminal: a row of barrel skylights across the roof instead of one ridge.
        for k in (3, 8, 13):
            if along_x:
                poly([iso(k - 1, 2, BH), iso(k + 1, 2, BH), iso(k + 1, 14, BH), iso(k - 1, 14, BH)], SKY)
                d.line([iso(k, 2, BH), iso(k, 14, BH)], fill=shade(SKY, 1.3))
            else:
                poly([iso(2, k - 1, BH), iso(2, k + 1, BH), iso(14, k + 1, BH), iso(14, k - 1, BH)], SKY)
                d.line([iso(2, k, BH), iso(14, k, BH)], fill=shade(SKY, 1.3))
        along_x = None
    if along_x is None:
        pass
    elif along_x:
        poly([iso(0, 6.5, BH), iso(16, 6.5, BH), iso(16, 9.5, BH), iso(0, 9.5, BH)], SKY)
        d.line([iso(0, 8, BH), iso(16, 8, BH)], fill=shade(SKY, 1.25))
    else:
        poly([iso(6.5, 0, BH), iso(9.5, 0, BH), iso(9.5, 16, BH), iso(6.5, 16, BH)], SKY)
        d.line([iso(8, 0, BH), iso(8, 16, BH)], fill=shade(SKY, 1.25))
    # A small rooftop plant box away from the skylight.
    bu, bv = (11, 3) if not along_x else (3, 11)
    if terminal:
        bu, bv = 5, 5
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
    return (W2, H2, -31, -BH, bytes(data))


for mask in range(16):
    sprites.append(make_building(mask))

# 38 cargo stand markings: a white box outline with a white "lead-in" line and two short bars, plain apron
# inside (overlay on a stand), so cargo stands don't look like the orange de-icing pads.
WHITE_M = nearest((236, 236, 236))
b = blank()
for a, c in ((2.5, 13.5),):
    line(b, a, a, a, c, WHITE_M); line(b, a, c, c, c, WHITE_M)
    line(b, c, c, c, a, WHITE_M); line(b, c, a, a, a, WHITE_M)
line(b, 8, 2.5, 8, 13.5, WHITE_M, 1)
for k in (5, 11):
    line(b, k, 6.5, k, 9.5, WHITE_M, 1)
sprites.append((W, H, XO, YO, bytes(b)))

# 39-42 hangar from Fake Airport Objects (GPL v2+, by Quast65), door facing SE, SW, NW, NE.
for idx in [3852, 3853, 3854, 3855]:
    sprites.append(fao[idx])

# 43 control tower, also from Fake Airport Objects.
sprites.append(fao[3353])


def make_warehouse(front_x):
    """44-45 a cargo warehouse drawn for this fork: a long low shed of ribbed metal with roll-up doors and a
    loading dock on the side facing the stands, and roof-lights. front_x: the doors face along X (else Y)."""
    H = 16
    W2, H2 = 64, 32 + H + 1
    rgb = Image.new('RGB', (W2, H2), (0, 0, 0))
    alpha = Image.new('L', (W2, H2), 0)
    d, a = ImageDraw.Draw(rgb), ImageDraw.Draw(alpha)
    def P(u, v, h):
        return (31.5 + 2 * (v - u), u + v + H - h)
    def poly(pts, c):
        d.polygon(pts, fill=c); a.polygon(pts, fill=255)
    def ln(p0, p1, c):
        d.line([p0, p1], fill=c); a.line([p0, p1], fill=255)
    WALL, RIB, DOOR, DOOR_LINE, DOCK, ROOF, ROOF_LIGHT, BAND = (204, 202, 194), (168, 166, 160), (148, 150, 152), (116, 118, 122), (120, 118, 112), (150, 152, 150), (200, 214, 224), (64, 96, 160)
    u0, u1, v0, v1, wh = 1, 15, 1, 15, 11
    faces = (('left', (u1, v0), (u1, v1), 0.84), ('right', (u1, v1), (u0, v1), 1.0))
    for face, p, q, light in faces:
        poly([P(*p, 0), P(*q, 0), P(*q, wh), P(*p, wh)], shade(WALL, light))
        poly([P(*p, wh - 2), P(*q, wh - 2), P(*q, wh), P(*p, wh)], shade(BAND, light))
        n = 14
        for k in range(1, n):
            f = k / n
            m = (p[0] + (q[0] - p[0]) * f, p[1] + (q[1] - p[1]) * f)
            ln(P(*m, 0), P(*m, wh - 2), shade(RIB, light))
        doors_here = (face == 'left') == front_x
        if doors_here:
            # Loading dock along the face, then three roll-up doors.
            poly([P(*p, 0), P(*q, 0), P(*q, 2), P(*p, 2)], shade(DOCK, light))
            for k in range(3):
                f0, f1 = (k * 4 + 1.5) / 13, (k * 4 + 4.5) / 13
                a0 = (p[0] + (q[0] - p[0]) * f0, p[1] + (q[1] - p[1]) * f0)
                a1 = (p[0] + (q[0] - p[0]) * f1, p[1] + (q[1] - p[1]) * f1)
                poly([P(*a0, 2), P(*a1, 2), P(*a1, 8), P(*a0, 8)], shade(DOOR, light))
                for h in (3.5, 5, 6.5):
                    ln(P(*a0, h), P(*a1, h), shade(DOOR_LINE, light))
    # Flat roof with a low ridge and two strips of roof-lights.
    poly([P(u0, v0, wh), P(u1, v0, wh), P(u1, v1, wh), P(u0, v1, wh)], ROOF)
    for k in (0.3, 0.7):
        if front_x:
            poly([P(u0 + 1, v0 + 14 * k - 0.6, wh), P(u1 - 1, v0 + 14 * k - 0.6, wh), P(u1 - 1, v0 + 14 * k + 0.6, wh), P(u0 + 1, v0 + 14 * k + 0.6, wh)], ROOF_LIGHT)
        else:
            poly([P(u0 + 14 * k - 0.6, v0 + 1, wh), P(u0 + 14 * k + 0.6, v0 + 1, wh), P(u0 + 14 * k + 0.6, v1 - 1, wh), P(u0 + 14 * k - 0.6, v1 - 1, wh)], ROOF_LIGHT)
    data = bytearray(W2 * H2)
    px, al = rgb.load(), alpha.load()
    for y in range(H2):
        for x in range(W2):
            if al[x, y] > 127:
                data[y * W2 + x] = to_index(px[x, y])
    return (W2, H2, -31, -H, bytes(data))


def crop(e):
    """Cut a small object out of a full-tile sprite, keeping its position via the offsets."""
    w, h, xo, yo, raw = e
    xs = [k % w for k, b in enumerate(raw) if b]
    ys = [k // w for k, b in enumerate(raw) if b]
    x0, x1, y0, y1 = min(xs), max(xs), min(ys), max(ys)
    nw, nh = x1 - x0 + 1, y1 - y0 + 1
    data = bytes(raw[(y0 + y) * w + x0 + x] for y in range(nh) for x in range(nw))
    return (nw, nh, xo + x0, yo + y0, data)


sprites.append(make_warehouse(True))
sprites.append(make_warehouse(False))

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

# 71-74 one-way taxiway arrows pointing NE, SE, SW, NW: a white arrow on the centre line.
WHITE = nearest((240, 240, 240))
# Tile-local unit vectors (u along X, v along Y) for NE, SE, SW, NW.
for du, dv in ((-1, 0), (0, 1), (1, 0), (0, -1)):
    b = blank()
    cu, cv = 8, 8
    tip = (cu + du * 5, cv + dv * 5)
    tail = (cu - du * 4, cv - dv * 4)
    line(b, tail[0], tail[1], tip[0], tip[1], WHITE, 2)
    # Arrow head: two strokes back from the tip, to either side.
    pu, pv = -dv, du  # perpendicular
    for side in (1, -1):
        line(b, tip[0], tip[1], tip[0] - du * 3 + pu * 3 * side, tip[1] - dv * 3 + pv * 3 * side, WHITE, 2)
    sprites.append((W, H, XO, YO, bytes(b)))


def landmark(draw_fn, height):
    """Draw a landmark into a 64 x (32 + height) image whose bottom 32 rows are the ground tile."""
    W2, H2 = 64, 32 + height
    rgb = Image.new('RGB', (W2, H2), (0, 0, 0))
    alpha = Image.new('L', (W2, H2), 0)
    d, a = ImageDraw.Draw(rgb), ImageDraw.Draw(alpha)
    gx, gy = 31.5, height + 16  # centre of the ground tile

    def poly(pts, colour):
        d.polygon(pts, fill=colour)
        a.polygon(pts, fill=255)

    def ell(box, colour):
        d.ellipse(box, fill=colour)
        a.ellipse(box, fill=255)

    def ln(pts, colour, width=1):
        d.line(pts, fill=colour, width=width)
        a.line(pts, fill=255, width=width)

    draw_fn(poly, ell, ln, gx, gy)
    data = bytearray(W2 * H2)
    px, al = rgb.load(), alpha.load()
    for y in range(H2):
        for x in range(W2):
            if al[x, y] > 127:
                data[y * W2 + x] = to_index(px[x, y])
    return (W2, H2, -31, -height, bytes(data))


# 75 a tall control tower with a flared crown (drawn for this fork, after the Los Angeles tower).
def lax_tower(poly, ell, ln, gx, gy):
    PAVE, PAVE_D = (188, 184, 172), (150, 146, 136)
    poly([(gx, gy - 9), (gx + 18, gy), (gx, gy + 9), (gx - 18, gy)], PAVE)       # plaza
    poly([(gx - 18, gy), (gx, gy + 9), (gx, gy + 10), (gx - 18, gy + 1)], PAVE_D)
    base_y, top_y = gy, gy - 72
    # Tapering shaft: lit left half, shaded right half, with a dark slot up the middle.
    for y in range(int(top_y), int(base_y) + 1):
        t = (base_y - y) / (base_y - top_y)
        hw = 5.5 - 2.5 * t
        ln([(gx - hw, y), (gx, y)], (226, 220, 204))
        ln([(gx, y), (gx + hw, y)], (178, 172, 158))
    ln([(gx, top_y + 4), (gx, base_y - 2)], (120, 116, 108))
    # Glass cab.
    cy = top_y - 2
    poly([(gx - 9, cy), (gx + 9, cy), (gx + 9, cy - 7), (gx - 9, cy - 7)], (60, 96, 140))
    ln([(gx - 9, cy - 4), (gx + 9, cy - 4)], (120, 160, 200))
    for x in range(-8, 9, 3):
        ln([(gx + x, cy), (gx + x, cy - 7)], (36, 60, 92))
    poly([(gx - 10, cy), (gx + 10, cy), (gx + 9, cy + 2), (gx - 9, cy + 2)], (236, 236, 230))
    poly([(gx - 10, cy - 7), (gx + 10, cy - 7), (gx + 10, cy - 9), (gx - 10, cy - 9)], (236, 236, 230))
    # Flared crown of white fins opening upwards.
    crown_b, crown_t = cy - 9, cy - 24
    for i, x0 in enumerate(range(-4, 5, 2)):
        x1 = x0 * 3.2
        col = (246, 246, 242) if x0 <= 0 else (206, 206, 200)
        ln([(gx + x0, crown_b), (gx + x1, crown_t)], col, 2)
    ln([(gx - 13, crown_t), (gx + 13, crown_t)], (246, 246, 242))
    # Mast with a red light.
    ln([(gx, crown_t), (gx, crown_t - 6)], (200, 200, 196))
    poly([(gx - 1, crown_t - 7), (gx + 1, crown_t - 7), (gx + 1, crown_t - 5), (gx - 1, crown_t - 5)], (212, 40, 32))


sprites.append(landmark(lax_tower, 104))


# 76 a white saucer on crossed parabolic arches (drawn for this fork, after the Los Angeles Theme Building).
def theme_building(poly, ell, ln, gx, gy):
    PAVE, LAWN = (196, 192, 180), (96, 150, 64)
    poly([(gx, gy - 14), (gx + 28, gy), (gx, gy + 14), (gx - 28, gy)], LAWN)
    poly([(gx, gy - 9), (gx + 18, gy), (gx, gy + 9), (gx - 18, gy)], PAVE)
    disc_y = gy - 30
    WHITE, SHADE = (250, 250, 246), (196, 198, 196)
    # Central core and the saucer.
    poly([(gx - 3, gy), (gx + 3, gy), (gx + 3, disc_y), (gx - 3, disc_y)], (230, 230, 226))
    ell([gx - 18, disc_y - 5, gx + 18, disc_y + 5], (214, 216, 214))
    ell([gx - 18, disc_y - 6, gx + 18, disc_y + 3], WHITE)
    ell([gx - 12, disc_y - 5, gx + 12, disc_y + 0], (90, 130, 170))  # restaurant windows
    ell([gx - 9, disc_y - 7, gx + 9, disc_y - 2], WHITE)
    # Two crossed parabolic arches from opposite corners, meeting above the saucer.
    import math
    for (x0, y0), (x1, y1), col in (((gx - 24, gy), (gx + 24, gy), SHADE), ((gx, gy - 12), (gx, gy + 12), WHITE)):
        pts = []
        for k in range(21):
            t = k / 20
            x = x0 + (x1 - x0) * t
            ybase = y0 + (y1 - y0) * t
            y = ybase - 42 * (1 - (2 * t - 1) ** 2)
            pts.append((x, y))
        ln(pts, col, 3)


sprites.append(landmark(theme_building, 52))

# 77-92 main terminal building, + neighbour mask like the concourse: taller, with barrel skylights.
BH, GF = 30, 9
for mask in range(16):
    sprites.append(make_building(mask, terminal=True))
BH, GF = 22, 6


# 93 fire station: red-brick hall with three garage doors, a flat roof and a hose-drying tower.
def fire_station(poly, ell, ln, gx, gy):
    BRICK, BRICK_D, ROOF, DOOR = (178, 64, 48), (138, 48, 36), (150, 150, 146), (226, 210, 190)
    h = 14
    # Footprint: most of the tile. Corners in screen space: top, right, bottom, left of the box base.
    T, R, B, L = (gx, gy - 13), (gx + 26, gy), (gx, gy + 13), (gx - 26, gy)
    poly([L, B, (B[0], B[1] - h), (L[0], L[1] - h)], BRICK_D)    # SW face
    poly([B, R, (R[0], R[1] - h), (B[0], B[1] - h)], BRICK)      # SE face (front with doors)
    poly([(T[0], T[1] - h), (R[0], R[1] - h), (B[0], B[1] - h), (L[0], L[1] - h)], ROOF)
    for k in range(3):
        x0 = B[0] + 3 + k * 8
        y0 = B[1] - 1 - (k * 8 + 3) / 2
        poly([(x0, y0), (x0 + 6, y0 - 3), (x0 + 6, y0 - 12), (x0, y0 - 9)], DOOR)
        ln([(x0, y0 - 5), (x0 + 6, y0 - 8)], (180, 160, 140))
    # Hose-drying tower at the back corner.
    tx, ty = gx - 14, gy - 6
    poly([(tx - 4, ty - h), (tx + 4, ty - h), (tx + 4, ty - h - 18), (tx - 4, ty - h - 18)], BRICK)
    poly([(tx - 4, ty - h - 18), (tx, ty - h - 21), (tx + 4, ty - h - 18)], ROOF)
    # A white sign band.
    ln([(B[0] + 2, B[1] - h + 2), (R[0] - 2, R[1] - h + 2)], (240, 240, 236))


sprites.append(landmark(fire_station, 42))

# 94-95 airport fire engine, along X, Y: red body with a white stripe, cab with a windscreen, a silver
# ladder on the roof, a red/blue light bar and black wheels. Centred on world (8, 8).
def vehicle(boxes, lines, along_x):
    """Draw boxes (x0, y0, z0, x1, y1, z1, top, left, right) and lines (pts in world xyz, colour) in RGB,
    world units at 2x scale, then map to the palette. Returns a sprite placed like a tile sprite."""
    from PIL import Image, ImageDraw
    S = 1.0
    def scr(x, y, z):
        return (2 * (y - x) * S + 48, (x + y) * S - z * S + 48)
    img = Image.new('RGB', (96, 96), (0, 0, 0))
    al = Image.new('L', (96, 96), 0)
    d, a = ImageDraw.Draw(img), ImageDraw.Draw(al)
    def poly(pts, c):
        d.polygon(pts, fill=c); a.polygon(pts, fill=255)
    for (x0, y0, z0, x1, y1, z1, top, left, right) in boxes:
        if not along_x:
            x0, y0, x1, y1 = y0, x0, y1, x1
            left, right = right, left
        poly([scr(x1, y0, z0), scr(x1, y1, z0), scr(x1, y1, z1), scr(x1, y0, z1)], left)
        poly([scr(x0, y1, z0), scr(x1, y1, z0), scr(x1, y1, z1), scr(x0, y1, z1)], right)
        poly([scr(x0, y0, z1), scr(x1, y0, z1), scr(x1, y1, z1), scr(x0, y1, z1)], top)
    for pts, c in lines:
        q = [scr(*((p[1], p[0], p[2]) if not along_x else p)) for p in pts]
        d.line(q, fill=c); a.line(q, fill=255)
    px, ap = img.load(), al.load()
    xs = [x for x in range(96) for y in range(96) if ap[x, y] > 127]
    ys = [y for x in range(96) for y in range(96) if ap[x, y] > 127]
    bx0, bx1, by0, by1 = min(xs), max(xs), min(ys), max(ys)
    w, h = bx1 - bx0 + 1, by1 - by0 + 1
    data = bytearray(w * h)
    for y in range(h):
        for x in range(w):
            if ap[bx0 + x, by0 + y] > 127:
                data[y * w + x] = to_index(px[bx0 + x, by0 + y])
    return (w, h, bx0 - 48, by0 - 48, bytes(data))

def fire_engine(along_x, backwards=False):
    RED, RED_L, RED_D = (204, 30, 26), (232, 60, 52), (150, 20, 18)
    BLACK, GLASS, SILVER, WHITE = (28, 28, 28), (80, 120, 160), (200, 200, 204), (244, 244, 240)
    # Along X: front (cab) at the low-x end. Centre (8, 8); length 10, width 4.
    boxes = [
        (4.6, 9.6, 0.0, 5.8, 10.2, 2.0, BLACK, BLACK, BLACK),   # front wheel, near side
        (10.2, 9.6, 0.0, 11.4, 10.2, 2.0, BLACK, BLACK, BLACK), # rear wheel, near side
        (6.4, 6.2, 1.0, 12.6, 9.8, 6.0, RED_L, RED, RED_D),     # body
        (3.6, 6.2, 1.0, 6.4, 9.8, 7.0, RED_L, RED, RED_D),      # cab, a little taller
        (3.6, 6.4, 4.0, 3.8, 9.6, 6.4, GLASS, GLASS, GLASS),    # windscreen
        (4.2, 6.8, 7.0, 5.8, 9.2, 7.8, (220, 30, 30), (40, 60, 220), (220, 30, 30)),  # light bar
    ]
    lines = [
        ([(6.6, 9.8, 3.4), (12.4, 9.8, 3.4)], WHITE),           # stripe along the side
        ([(6.4, 6.9, 6.4), (12.6, 6.9, 6.6)], SILVER),           # ladder rails on the roof
        ([(6.4, 9.1, 6.4), (12.6, 9.1, 6.6)], SILVER),
    ] + [([(x, 6.9, 6.5), (x, 9.1, 6.5)], SILVER) for x in (7.4, 8.8, 10.2, 11.6)]
    if backwards:
        # Facing the other way: the cab at the high end.
        boxes = [(16 - b[3], b[1], b[2], 16 - b[0], b[4], b[5], b[6], b[7], b[8]) for b in boxes]
        lines = [([(16 - p[0], p[1], p[2]) for p in pts], c) for pts, c in lines]
    return vehicle(boxes, lines, along_x)

sprites.append(fire_engine(True))
sprites.append(fire_engine(False))

# 96 de-icing pad markings: an orange box outline with green-tinted (glycol) hatching.
b = blank()
OR2, GLY = nearest((232, 140, 32)), nearest((96, 160, 96))
for a2, c2 in ((1.5, 14.5),):
    line(b, a2, a2, a2, c2, OR2); line(b, a2, c2, c2, c2, OR2)
    line(b, c2, c2, c2, a2, OR2); line(b, c2, a2, a2, a2, OR2)
for k in range(4, 13, 3):
    line(b, k, 3, k, 13, GLY, 1)
sprites.append((W, H, XO, YO, bytes(b)))

# 97-98 de-icing truck with a raised boom, along X, Y: white body, orange boom. Centred on world (8, 8).
def deicer(lx, ly):
    w, h, xo, yo, data = iso_box(lx, ly, 3, 8, 8, nearest((236, 236, 230)), nearest((180, 180, 176)), nearest((236, 236, 230)), nearest((232, 140, 32)))
    # Extend upwards for the boom: add 10 rows on top with a diagonal orange line.
    nh = h + 10
    nd = bytearray(w * nh)
    nd[10 * w:] = data
    boom = nearest((232, 140, 32))
    for k in range(10):
        x = min(w - 1, w // 2 + k // 2)
        nd[(10 - k) * w + x] = boom
    return (w, nh, xo, yo - 10, bytes(nd))
sprites.append(deicer(7, 3))
sprites.append(deicer(3, 7))


# 99-102 runway threshold lights at the outer edge of a runway end (+ DiagDirection of that edge): a row of
# green lights on the approach side, red just inside them for aircraft rolling towards the end.
GREEN_L, RED_L, WHITE_L, AMBER_L = nearest((60, 236, 80)), nearest((236, 40, 40)), nearest((252, 252, 252)), nearest((252, 200, 80))
def dot(buf, u, v, colour):
    plot(buf, u, v, colour, 2)
    px = int(round(31 + 2 * (v - u))); py = int(round(u + v)) + 1
    for dx in range(2):
        if 0 <= px + dx < W and 0 <= py < H:
            buf[py * W + px + dx] = colour
for edge in ['NE', 'SE', 'SW', 'NW']:
    b = blank()
    for k in range(2, 15, 2):
        for off, colour in ((0.8, GREEN_L), (2.2, RED_L)):
            if edge == 'NE': dot(b, off, k, colour)
            elif edge == 'SW': dot(b, 16 - off, k, colour)
            elif edge == 'NW': dot(b, k, off, colour)
            else: dot(b, k, 16 - off, colour)
    sprites.append((W, H, XO, YO, bytes(b)))

# 103-104 approach lights on the ground beyond a runway end, approach along X, along Y: white centre-line
# barrettes with a crossbar in the middle of the tile.
for axis in ('X', 'Y'):
    b = blank()
    for k in (2, 5, 8, 11, 14):
        for w2 in (7.2, 8.0, 8.8):
            dot(b, k, w2, WHITE_L) if axis == 'X' else dot(b, w2, k, WHITE_L)
    for w2 in range(3, 14, 2):
        dot(b, 8, w2, AMBER_L) if axis == 'X' else dot(b, w2, 8, AMBER_L)
    sprites.append((W, H, XO, YO, bytes(b)))

# 105 sequenced-flasher burst: the "rabbit" running towards the runway while an aircraft is on final.
b = blank()
for du in (-1, 0, 1):
    for dv in (-1, 0, 1):
        dot(b, 8 + du * 0.8, 8 + dv * 0.8, WHITE_L)
for du, dv in ((-2.4, 0), (2.4, 0), (0, -2.4), (0, 2.4)):
    dot(b, 8 + du, 8 + dv, nearest((200, 220, 252)))
sprites.append((W, H, XO, YO, bytes(b)))


# 106-109 taxiway centre-line curves: a quarter circle joining the middles of two neighbouring edges, round the
# corner they share, for bends and the fillets at junctions. Pairs (NE, SE), (SE, SW), (SW, NW), (NW, NE).
import math
MID = {'NE': (0, 8), 'SE': (8, 16), 'SW': (16, 8), 'NW': (8, 0)}
CORNER = {('NE', 'SE'): (0, 16), ('SE', 'SW'): (16, 16), ('SW', 'NW'): (16, 0), ('NW', 'NE'): (0, 0)}
for pair in [('NE', 'SE'), ('SE', 'SW'), ('SW', 'NW'), ('NW', 'NE')]:
    b = blank()
    cu, cv = CORNER[pair]
    (au, av), (bu, bv) = MID[pair[0]], MID[pair[1]]
    a0 = math.atan2(av - cv, au - cu); a1 = math.atan2(bv - cv, bu - cu)
    if a1 - a0 > math.pi: a1 -= 2 * math.pi
    if a0 - a1 > math.pi: a0 -= 2 * math.pi
    for i in range(101):
        t = a0 + (a1 - a0) * i / 100
        plot(b, cu + 8 * math.cos(t), cv + 8 * math.sin(t), YELLOW, 2)
    sprites.append((W, H, XO, YO, bytes(b)))

# 110-113 taxiway shoulders: a darker band of asphalt along an edge where the pavement meets grass (+ NE, SE, SW, NW).
SHOULDER = nearest((52, 52, 52))
for edge in ['NE', 'SE', 'SW', 'NW']:
    b = blank()
    k = 0.0
    while k <= 1.75:
        if edge == 'NE': line(b, k, 0, k, 16, SHOULDER, 2)
        elif edge == 'SW': line(b, 16 - k, 0, 16 - k, 16, SHOULDER, 2)
        elif edge == 'NW': line(b, 0, k, 16, k, SHOULDER, 2)
        else: line(b, 0, 16 - k, 16, 16 - k, SHOULDER, 2)
        k += 0.25
    sprites.append((W, H, XO, YO, bytes(b)))


# 114 holding ramp: a parking box of yellow dashes with a yellow lead-in line along the middle and a stop bar,
# where departures wait out of the way when their gate is needed.
b = blank()
k = 1.5
while k < 14.6:
    for (u0, v0, u1, v1) in ((k, 1.5, k + 1.2, 1.5), (k, 14.5, k + 1.2, 14.5), (1.5, k, 1.5, k + 1.2), (14.5, k, 14.5, k + 1.2)):
        line(b, u0, v0, u1, v1, YELLOW, 2)
    k += 2.4
line(b, 3, 8, 13, 8, YELLOW, 2)
line(b, 8, 4, 8, 12, YELLOW, 2)
sprites.append((W, H, XO, YO, bytes(b)))


# 115-162 big maintenance hangars, built from several tiles: a tall shed of light cladding with a company
# coloured band and a shallow curved roof. + neighbour mask (bit = DiagDirection with more hangar there; outer
# walls only where there is none). 115-130 plain, 131-146 with a big door on the south-west face, 147-162 on
# the south-east face.
def make_big_hangar(mask, door, open_door=False):
    H = 26
    W2, H2 = 64, 32 + H + 2
    rgb = Image.new('RGB', (W2, H2), (0, 0, 0))
    alpha = Image.new('L', (W2, H2), 0)
    d, a = ImageDraw.Draw(rgb), ImageDraw.Draw(alpha)
    def P(u, v, h):
        return (31.5 + 2 * (v - u), u + v + H + 1 - h)
    def poly(pts, c):
        d.polygon(pts, fill=c); a.polygon(pts, fill=255)
    def ln(p0, p1, c):
        d.line([p0, p1], fill=c); a.line([p0, p1], fill=255)
    WALL, RIB, DOOR, DOOR_LINE, ROOF, ROOF_RIB = (222, 224, 226), (188, 192, 196), (120, 124, 130), (92, 96, 102), (176, 180, 184), (150, 154, 158)
    wh = 20
    has = lambda k: (mask >> k) & 1
    # Inset the walls a little where the building ends, so separate hangars don't touch.
    u0 = 0 if has(0) else 1; v1 = 16 if has(1) else 15; u1 = 16 if has(2) else 15; v0 = 0 if has(3) else 1
    faces = []
    if not has(2): faces.append(('SW', (u1, v0), (u1, v1), 0.84))
    if not has(1): faces.append(('SE', (u1, v1), (u0, v1), 1.0))
    for face, p, q, light in faces:
        poly([P(*p, 0), P(*q, 0), P(*q, wh), P(*p, wh)], shade(WALL, light))
        for k in range(1, 12):
            f = k / 12
            m = (p[0] + (q[0] - p[0]) * f, p[1] + (q[1] - p[1]) * f)
            ln(P(*m, 0), P(*m, wh - 3), shade(RIB, light))
        poly([P(*p, wh - 3), P(*q, wh - 3), P(*q, wh), P(*p, wh)], (1, 1, 1))
        if face == door:
            f0, f1 = 0.06, 0.94
            a0 = (p[0] + (q[0] - p[0]) * f0, p[1] + (q[1] - p[1]) * f0)
            a1 = (p[0] + (q[0] - p[0]) * f1, p[1] + (q[1] - p[1]) * f1)
            poly([P(*a0, 0), P(*a1, 0), P(*a1, wh - 5), P(*a0, wh - 5)], shade(DOOR, light))
            if open_door:
                # Door rolled up: the dark inside, an aircraft's tail fin standing in it, the door bunched at the top.
                poly([P(*a0, 0), P(*a1, 0), P(*a1, wh - 5), P(*a0, wh - 5)], (40, 40, 44))
                poly([P(*a0, wh - 7), P(*a1, wh - 7), P(*a1, wh - 5), P(*a0, wh - 5)], shade(DOOR, light))
                fm = 0.5
                c = (p[0] + (q[0] - p[0]) * fm, p[1] + (q[1] - p[1]) * fm)
                du, dv = (q[0] - p[0]) / 16, (q[1] - p[1]) / 16
                fin = [P(c[0] - 2.2 * du, c[1] - 2.2 * dv, 3), P(c[0] + 1.4 * du, c[1] + 1.4 * dv, 3),
                       P(c[0] + 0.6 * du, c[1] + 0.6 * dv, wh - 8), P(c[0] - 0.4 * du, c[1] - 0.4 * dv, wh - 8)]
                poly(fin, (236, 236, 236))
                poly([P(c[0] - 0.9 * du, c[1] - 0.9 * dv, 7), P(c[0] + 0.9 * du, c[1] + 0.9 * dv, 7),
                      P(c[0] + 0.7 * du, c[1] + 0.7 * dv, 10), P(c[0] - 0.7 * du, c[1] - 0.7 * dv, 10)], (1, 1, 1))
                poly([P(c[0] - 4.5 * du, c[1] - 4.5 * dv, 2.5), P(c[0] + 4.5 * du, c[1] + 4.5 * dv, 2.5),
                      P(c[0] + 4.5 * du, c[1] + 4.5 * dv, 3.5), P(c[0] - 4.5 * du, c[1] - 4.5 * dv, 3.5)], (210, 210, 210))
            else:
                for h in range(2, wh - 5, 2):
                    ln(P(*a0, h), P(*a1, h), shade(DOOR_LINE, light))
                for k in range(1, 4):
                    f = f0 + (f1 - f0) * k / 4
                    m = (p[0] + (q[0] - p[0]) * f, p[1] + (q[1] - p[1]) * f)
                    ln(P(*m, 0), P(*m, wh - 5), shade(DOOR_LINE, light))
    # Shallow curved roof, highest along the middle of the building's length.
    for i in range(8):
        h0 = wh + 2.5 * math.sin(math.pi * i / 8); h1 = wh + 2.5 * math.sin(math.pi * (i + 1) / 8)
        va = v0 + (v1 - v0) * i / 8; vb = v0 + (v1 - v0) * (i + 1) / 8
        poly([P(u0, va, h0), P(u1, va, h0), P(u1, vb, h1), P(u0, vb, h1)], shade(ROOF, 0.9 + 0.1 * math.sin(math.pi * i / 8)))
    for k in range(1, 4):
        uu = u0 + (u1 - u0) * k / 4
        for i in range(8):
            h0 = wh + 2.5 * math.sin(math.pi * i / 8); h1 = wh + 2.5 * math.sin(math.pi * (i + 1) / 8)
            ln(P(uu, v0 + (v1 - v0) * i / 8, h0), P(uu, v0 + (v1 - v0) * (i + 1) / 8, h1), ROOF_RIB)
    data = bytearray(W2 * H2)
    px, al = rgb.load(), alpha.load()
    for y in range(H2):
        for x in range(W2):
            if al[x, y] > 127:
                data[y * W2 + x] = CC_LIGHT if px[x, y] == (1, 1, 1) else to_index(px[x, y])
    return (W2, H2, -31, -(H + 2), bytes(data))

for door in (None, 'SW', 'SE'):
    for mask in range(16):
        sprites.append(make_big_hangar(mask, door))
# 163-194 the same doors rolled up, with an aircraft's tail showing inside: SW face, then SE face.
for door in ('SW', 'SE'):
    for mask in range(16):
        sprites.append(make_big_hangar(mask, door, True))


# 195-206 widebody gate: two jet bridges from the terminal to the aircraft's front and second doors, angled along
# its left side, like at big international airports. Pulled in, half out, docked (+4 each); + DiagDirection of
# the terminal from the gate.
def make_double_jetway(term_dir, reach):
    H = 12
    W2, H2 = 64, 32 + H + 1
    rgb = Image.new('RGB', (W2, H2), (0, 0, 0))
    alpha = Image.new('L', (W2, H2), 0)
    d, a = ImageDraw.Draw(rgb), ImageDraw.Draw(alpha)
    def P(u, v, h):
        return (31.5 + 2 * (v - u), u + v + H - h)
    def poly(pts, c):
        d.polygon(pts, fill=c); a.polygon(pts, fill=255)
    def ln(p0, p1, c):
        d.line([p0, p1], fill=c); a.line([p0, p1], fill=255)
    def rot(along, lat):
        # Dock on the side of the aircraft that faces the viewer, so the bridges aren't hidden behind it.
        if term_dir in (0, 1): lat = 16 - lat
        if term_dir == 0: return (along, lat)            # terminal NE (u = 0 edge)
        if term_dir == 2: return (16 - along, 16 - lat)  # terminal SW
        if term_dir == 3: return (16 - lat, along)       # terminal NW (v = 0 edge)
        return (lat, 16 - along)                         # terminal SE
    BODY, GLASS, LEG, CAB, ROT = (200, 200, 196), (88, 120, 156), (60, 60, 62), (150, 150, 146), (140, 140, 136)
    z0, z1 = 4.0, 7.5
    def bridge(start, door):
        (a0, l0), (a1, l1) = start, door
        a1 = a0 + (a1 - a0) * reach; l1 = l0 + (l1 - l0) * reach
        da, dl = a1 - a0, l1 - l0
        n = math.hypot(da, dl); pa, pl = -dl / n * 1.0, da / n * 1.0
        corners = [rot(a0 + pa, l0 + pl), rot(a1 + pa, l1 + pl), rot(a1 - pa, l1 - pl), rot(a0 - pa, l0 - pl)]
        # Supports under the far end and the middle.
        for f in (0.5, 0.92):
            m = rot(a0 + da * f, l0 + dl * f)
            ln(P(*m, 0), P(*m, z0), LEG)
        # Sides, the one further back first, then the roof and a strip of windows.
        sides = [(corners[0], corners[1]), (corners[3], corners[2])]
        sides.sort(key=lambda s: s[0][0] + s[0][1] + s[1][0] + s[1][1])
        for i, (p0, p1) in enumerate(sides):
            poly([P(*p0, z0), P(*p1, z0), P(*p1, z1), P(*p0, z1)], shade(BODY, 0.8 if i == 0 else 0.95))
            ln(P(*p0, z0 + 2.0), P(*p1, z0 + 2.0), GLASS)
        poly([P(*c, z1) for c in corners], BODY)
        # The cab at the door end.
        e = rot(a1, l1)
        poly([P(e[0] - 0.9, e[1] - 0.9, z0 - 0.2), P(e[0] + 0.9, e[1] - 0.9, z0 - 0.2), P(e[0] + 0.9, e[1] + 0.9, z0 - 0.2), P(e[0] - 0.9, e[1] + 0.9, z0 - 0.2)], CAB)
        poly([P(e[0] - 0.9, e[1] - 0.9, z1 + 0.3), P(e[0] + 0.9, e[1] - 0.9, z1 + 0.3), P(e[0] + 0.9, e[1] + 0.9, z1 + 0.3), P(e[0] - 0.9, e[1] + 0.9, z1 + 0.3)], CAB)
        # The rotunda where it leaves the terminal.
        r = rot(a0 + 0.6, l0)
        poly([P(r[0] - 1, r[1] - 1, z1 + 0.5), P(r[0] + 1, r[1] - 1, z1 + 0.5), P(r[0] + 1, r[1] + 1, z1 + 0.5), P(r[0] - 1, r[1] + 1, z1 + 0.5)], ROT)
    # Aircraft parks nose in, centreline at lat 8: front door about 3.5 from the building, the second door about 7.
    bridge((0.6, 0.3), (9.5, 5.6))
    bridge((0.6, 3.0), (4.6, 5.8))
    data = bytearray(W2 * H2)
    px, al = rgb.load(), alpha.load()
    for y in range(H2):
        for x in range(W2):
            if al[x, y] > 127:
                data[y * W2 + x] = to_index(px[x, y])
    return (W2, H2, -31, -H, bytes(data))

for reach in (0.35, 0.65, 1.0):
    for term_dir in range(4):
        sprites.append(make_double_jetway(term_dir, reach))


# 207-208 the airport fire engine facing the other way (cab at the high end), along X, Y.
sprites.append(fire_engine(True, True))
sprites.append(fire_engine(False, True))


# 209-336 cargo hub: one long, joined warehouse like an air freight hub. The airside half has a row of loading
# docks with roll-up doors facing the stands, a company coloured band and roof units; the landside strip behind it is
# a paved truck yard with trailers backed up to the building, some with a big-rig cab hitched. Index:
# 209 + (front DiagDirection * 16 + neighbour mask) * 2 + variant (two trailer patterns, by tile).
def make_cargo_hub(mask, front, variant, with_yard=True):
    H = 18
    W2, H2 = 64, 32 + H + 1
    rgb = Image.new('RGB', (W2, H2), (0, 0, 0))
    alpha = Image.new('L', (W2, H2), 0)
    d, a = ImageDraw.Draw(rgb), ImageDraw.Draw(alpha)
    def P(u, v, h):
        return (31.5 + 2 * (v - u), u + v + H - h)
    def poly(pts, c):
        d.polygon(pts, fill=c); a.polygon(pts, fill=255)
    def ln(p0, p1, c):
        d.line([p0, p1], fill=c); a.line([p0, p1], fill=255)
    def box(u0, v0, u1, v1, h0, h1, top, left, right):
        # Visible faces of an axis-aligned box: the u = u1 side, the v = v1 side, and the top.
        poly([P(u1, v0, h0), P(u1, v1, h0), P(u1, v1, h1), P(u1, v0, h1)], left)
        poly([P(u0, v1, h0), P(u1, v1, h0), P(u1, v1, h1), P(u0, v1, h1)], right)
        poly([P(u0, v0, h1), P(u1, v0, h1), P(u1, v1, h1), P(u0, v1, h1)], top)
    WALL, RIB, DOOR, DOOR_LINE, DOCK, ROOF, UNIT = (226, 226, 220), (196, 196, 190), (140, 144, 150), (110, 114, 120), (92, 92, 88), (170, 172, 170), (128, 130, 132)
    YARD, YARD_LINE = (96, 96, 98), (210, 210, 204)
    TRAILER = [(236, 236, 232), (220, 222, 226), (200, 204, 210)]
    CABS = [(180, 30, 30), (30, 70, 160), (230, 230, 228), (40, 120, 60), (220, 150, 30)]
    has = lambda k: (mask >> k) & 1
    back = (front + 2) % 4
    YARD_DEPTH = 6.5
    # Building footprint: the whole tile but the yard strip on the back side.
    u0 = 0 if has(0) else 0.5; v1 = 16 if has(1) else 15.5; u1 = 16 if has(2) else 15.5; v0 = 0 if has(3) else 0.5
    bu0, bv0, bu1, bv1 = u0, v0, u1, v1
    if with_yard:
        if back == 0: bu0 = YARD_DEPTH
        if back == 1: bv1 = 16 - YARD_DEPTH
        if back == 2: bu1 = 16 - YARD_DEPTH
        if back == 3: bv0 = YARD_DEPTH
    def yard():
        if not with_yard: return
        # The yard: paved strip with parking lines, then trailers in it, drawn first (the building is in front or behind).
        yu0, yv0, yu1, yv1 = {0: (0, v0, YARD_DEPTH, v1), 1: (u0, 16 - YARD_DEPTH, u1, 16), 2: (16 - YARD_DEPTH, v0, 16, v1), 3: (u0, 0, u1, YARD_DEPTH)}[back]
        poly([P(yu0, yv0, 0), P(yu1, yv0, 0), P(yu1, yv1, 0), P(yu0, yv1, 0)], YARD)
        along_u = back in (1, 3)  # Trailers stand along u when the yard is a strip along u.
        slots = [2.0, 6.0, 10.0, 14.0]
        import random
        rnd = random.Random(mask * 131 + front * 17 + variant * 7 + 3)
        for k, c in enumerate(slots):
            # Parking line between slots.
            lc = c + 2.0
            if lc < 16:
                if along_u: ln(P(lc, yv0 + 0.3, 0), P(lc, yv1 - 0.3, 0), YARD_LINE)
                else: ln(P(yu0 + 0.3, lc, 0), P(yu1 - 0.3, lc, 0), YARD_LINE)
            roll = rnd.random()
            if roll < 0.25: continue  # An empty bay.
            cab = roll > 0.6
            tc = TRAILER[rnd.randrange(len(TRAILER))]
            L = 4.6  # Trailer length, out from the building.
            if along_u:
                # Yard strip is v-side; trailers run in v, nose to the building.
                near = yv0 if back == 1 else yv1  # Edge against the building.
                sgn = 1 if back == 1 else -1
                t0, t1 = sorted((near + sgn * 0.2, near + sgn * (0.2 + L)))
                boxes = [(c - 0.8, t0, c + 0.8, t1, 0.4, 2.8, tc, shade(tc, 0.8), shade(tc, 0.92))]
                if cab:
                    cc = CABS[rnd.randrange(len(CABS))]
                    k0, k1 = sorted((near + sgn * (0.2 + L + 0.2), near + sgn * (0.2 + L + 1.8)))
                    boxes.append((c - 0.8, k0, c + 0.8, k1, 0.4, 2.4, cc, shade(cc, 0.8), shade(cc, 0.92)))
            else:
                near = yu0 if back == 2 else yu1
                sgn = 1 if back == 2 else -1
                t0, t1 = sorted((near + sgn * 0.2, near + sgn * (0.2 + L)))
                boxes = [(t0, c - 0.8, t1, c + 0.8, 0.4, 2.8, tc, shade(tc, 0.8), shade(tc, 0.92))]
                if cab:
                    cc = CABS[rnd.randrange(len(CABS))]
                    k0, k1 = sorted((near + sgn * (0.2 + L + 0.2), near + sgn * (0.2 + L + 1.8)))
                    boxes.append((k0, c - 0.8, k1, c + 0.8, 0.4, 2.4, cc, shade(cc, 0.8), shade(cc, 0.92)))
            # Far boxes first, so nearer ones paint over them.
            boxes.sort(key=lambda b: b[0] + b[1])
            for (a0, b0, a1, b1, h0, h1, top, left, right) in boxes:
                box(a0, b0, a1, b1, h0, h1, top, left, right)
    wh = 13
    def walls(u0, v0, u1, v1):
        faces = []
        # The SW face (u = u1) shows unless joined to a neighbour there or the yard is behind it on that side.
        if not has(2) or (with_yard and back == 2): faces.append(('SW', (u1, v0), (u1, v1), 0.84))
        if not has(1) or (with_yard and back == 1): faces.append(('SE', (u1, v1), (u0, v1), 1.0))
        for face, p, q, light in faces:
            poly([P(*p, 0), P(*q, 0), P(*q, wh), P(*p, wh)], shade(WALL, light))
            for k in range(1, 16):
                f = k / 16
                m = (p[0] + (q[0] - p[0]) * f, p[1] + (q[1] - p[1]) * f)
                ln(P(*m, 0), P(*m, wh - 3), shade(RIB, light))
            poly([P(*p, wh - 3), P(*q, wh - 3), P(*q, wh), P(*p, wh)], (1, 1, 1))
            is_front = (face == 'SW' and front == 2) or (face == 'SE' and front == 1)
            is_back = with_yard and ((face == 'SW' and back == 2) or (face == 'SE' and back == 1))
            if is_front or is_back:
                # Loading dock with roll-up doors: the airside towards the stands, the landside for the trucks.
                poly([P(*p, 0), P(*q, 0), P(*q, 2.5), P(*p, 2.5)], shade(DOCK, light))
                for k in range(4):
                    f0, f1 = (k * 4 + 0.8) / 16, (k * 4 + 3.2) / 16
                    a0 = (p[0] + (q[0] - p[0]) * f0, p[1] + (q[1] - p[1]) * f0)
                    a1 = (p[0] + (q[0] - p[0]) * f1, p[1] + (q[1] - p[1]) * f1)
                    poly([P(*a0, 2.5), P(*a1, 2.5), P(*a1, 8), P(*a0, 8)], shade(DOOR, light))
                    for h in (4, 5.5, 7):
                        ln(P(*a0, h), P(*a1, h), shade(DOOR_LINE, light))
        poly([P(u0, v0, wh), P(u1, v0, wh), P(u1, v1, wh), P(u0, v1, wh)], ROOF)
        for (cu, cv) in ((u0 + (u1 - u0) * 0.3, v0 + (v1 - v0) * 0.4), (u0 + (u1 - u0) * 0.7, v0 + (v1 - v0) * 0.65)):
            box(cu - 1, cv - 1, cu + 1, cv + 1, wh, wh + 1.5, UNIT, shade(UNIT, 0.8), shade(UNIT, 0.9))
    # Whichever is nearer the viewer is drawn last: the yard when it is on the south-west or south-east side.
    if back in (1, 2):
        walls(bu0, bv0, bu1, bv1)
        yard()
    else:
        yard()
        walls(bu0, bv0, bu1, bv1)
    data = bytearray(W2 * H2)
    px, al = rgb.load(), alpha.load()
    for y in range(H2):
        for x in range(W2):
            if al[x, y] > 127:
                data[y * W2 + x] = CC_LIGHT if px[x, y] == (1, 1, 1) else to_index(px[x, y])
    return (W2, H2, -31, -H, bytes(data))

for front in range(4):
    for mask in range(16):
        for variant in range(2):
            sprites.append(make_cargo_hub(mask, front, variant))


# 337 airline area marker on a gate, shown while building: a band round the stand in company colours, recoloured
# per area (red, light blue, purple).
b = blank()
k = 0.0
while k <= 1.2:
    line(b, 1 + k, 1 + k, 1 + k, 15 - k, CC_LIGHT, 2); line(b, 1 + k, 15 - k, 15 - k, 15 - k, CC_LIGHT, 2)
    line(b, 15 - k, 15 - k, 15 - k, 1 + k, CC_LIGHT, 2); line(b, 15 - k, 1 + k, 1 + k, 1 + k, CC_LIGHT, 2)
    k += 0.4
sprites.append((W, H, XO, YO, bytes(b)))



# 338-341 jet bridge docked at a narrowbody's door (shorter reach than the old full dock), NE, SE, SW, NW.
for k, idx in enumerate([30, 31, 32, 33]):
    sprites.append(cut_jetway(aao[idx], JET_VECS[k], 0.45))
# 342-405 cargo hub without a truck yard: the whole tile is warehouse, for buildings with no road behind them.
# 342 + front DiagDirection * 16 + neighbour mask.
for front in range(4):
    for mask in range(16):
        sprites.append(make_cargo_hub(mask, front, 0, with_yard=False))

# 406-413 apron bus, 414-421 stair truck: each in the 8 OpenTTD directions (N, NE, E, SE, S, SW, W, NW = the way
# it is heading), so they can turn corners smoothly like road vehicles. Centred on world (8, 8).
def vehicle_dir(boxes, lines, direction):
    """Like vehicle(), but the model (front at the low-x end, heading NE) is turned to face the given OpenTTD
    direction, in steps of 45 degrees. Faces are lit by which way they face."""
    import math
    from PIL import Image, ImageDraw
    th = -math.radians((direction - 1) * 45)
    c, s_ = math.cos(th), math.sin(th)
    def rot(x, y):
        x, y = x - 8, y - 8
        return (x * c - y * s_ + 8, x * s_ + y * c + 8)
    def scr(x, y, z):
        return (2 * (y - x) + 48, (x + y) - z + 48)
    img = Image.new('RGB', (96, 96), (0, 0, 0))
    al = Image.new('L', (96, 96), 0)
    d, a = ImageDraw.Draw(img), ImageDraw.Draw(al)
    def poly(pts, col):
        d.polygon(pts, fill=col); a.polygon(pts, fill=255)
    def shade(col, f):
        return tuple(max(0, min(255, int(v * f))) for v in col)
    order = []
    for b in boxes:
        x0, y0, z0, x1, y1, z1, top, side = b
        cx, cy = rot((x0 + x1) / 2, (y0 + y1) / 2)
        order.append((z1 > 1.5, cx + cy, z0, b))  # Wheels first: the body sits on them.
    order.sort(key=lambda o: (o[0], o[1], o[2]))
    for _, _, _, (x0, y0, z0, x1, y1, z1, top, side) in order:
        corners = [rot(x0, y0), rot(x1, y0), rot(x1, y1), rot(x0, y1)]
        for i in range(4):
            p, q = corners[i], corners[(i + 1) % 4]
            # Outward normal of this side (corners go round the box one way).
            nx, ny = (q[1] - p[1]), -(q[0] - p[0])
            mx, my = (p[0] + q[0]) / 2 - (corners[0][0] + corners[2][0]) / 2, (p[1] + q[1]) / 2 - (corners[0][1] + corners[2][1]) / 2
            if nx * mx + ny * my < 0: nx, ny = -nx, -ny
            if nx + ny <= 0: continue  # Facing away from the viewer.
            ln = math.hypot(nx, ny) or 1
            f = 0.72 + 0.22 * (ny / ln) - 0.06 * (nx / ln)
            poly([scr(p[0], p[1], z0), scr(q[0], q[1], z0), scr(q[0], q[1], z1), scr(p[0], p[1], z1)], shade(side, f))
        poly([scr(x, y, z1) for x, y in corners], top)
    for pts, col in lines:
        q = [scr(*rot(x, y), z) for x, y, z in pts]
        d.line(q, fill=col); a.line(q, fill=255)
    px, ap = img.load(), al.load()
    xs = [x for x in range(96) for y in range(96) if ap[x, y] > 127]
    ys = [y for x in range(96) for y in range(96) if ap[x, y] > 127]
    bx0, bx1, by0, by1 = min(xs), max(xs), min(ys), max(ys)
    w, h = bx1 - bx0 + 1, by1 - by0 + 1
    data = bytearray(w * h)
    for y in range(h):
        for x in range(w):
            if ap[bx0 + x, by0 + y] > 127:
                data[y * w + x] = to_index(px[bx0 + x, by0 + y])
    return (w, h, bx0 - 48, by0 - 48, bytes(data))

def apron_bus(direction):
    # A low-floor airside bus, about half the length of a regional jet: white, a band of blue windows all round, a
    # grey roof, black wheels.
    WHITE, ROOF, BLACK, GLASS = (240, 240, 238), (196, 198, 204), (28, 28, 28), (64, 104, 166)
    boxes = [
        (4.8, 6.5, 0.0, 5.8, 9.5, 1.0, BLACK, BLACK),      # front wheels
        (10.2, 6.5, 0.0, 11.2, 9.5, 1.0, BLACK, BLACK),    # rear wheels
        (4.0, 6.4, 0.5, 12.0, 9.6, 2.3, WHITE, WHITE),     # lower body
        (4.0, 6.4, 2.3, 12.0, 9.6, 3.7, GLASS, GLASS),     # windows
        (4.0, 6.4, 3.7, 12.0, 9.6, 4.5, ROOF, WHITE),      # roof
    ]
    return vehicle_dir(boxes, [], direction)

def stair_truck(direction):
    # A small yellow truck with white stairs rising forward over its cab to an aircraft's door, handrails each side.
    YELLOW, YEL_T, WHITE, BLACK, GLASS, RAIL = (232, 180, 30), (246, 204, 70), (236, 236, 232), (28, 28, 28), (70, 110, 170), (200, 200, 204)
    boxes = [
        (4.6, 6.4, 0.0, 5.8, 9.6, 1.2, BLACK, BLACK),      # front wheels
        (10.4, 6.4, 0.0, 11.6, 9.6, 1.2, BLACK, BLACK),    # rear wheels
        (4.0, 6.6, 0.6, 12.4, 9.4, 1.8, YEL_T, YELLOW),    # chassis
        (9.6, 6.6, 1.8, 12.4, 9.4, 4.2, YEL_T, YELLOW),    # cab at the back
    ]
    # Stairs: steps climbing from the back of the bed to the front, over the cab's line, up to the door.
    for k in range(6):
        x1 = 9.4 - k * 1.0
        boxes.append((x1 - 1.0, 7.0, 1.8, x1, 9.0, 2.6 + k * 1.0, WHITE, WHITE))
    lines = [
        ([(9.6, 6.8, 4.4), (3.4, 6.8, 8.6)], RAIL), ([(9.6, 9.2, 4.4), (3.4, 9.2, 8.6)], RAIL),
        ([(12.4, 7.2, 3.0), (12.4, 8.8, 3.0)], GLASS),     # rear window of the cab
    ]
    return vehicle_dir(boxes, lines, direction)

for d_ in range(8):
    sprites.append(apron_bus(d_))
for d_ in range(8):
    sprites.append(stair_truck(d_))
assert len(sprites) == 422, len(sprites)

def baggage_tug(direction):
    # A low baggage tug: yellow body, a small dark cab with a white roof at the back, a tow bar behind.
    YELLOW, YEL_T, BLACK, CAB, ROOF = (226, 172, 28), (244, 200, 64), (28, 28, 28), (52, 56, 64), (232, 232, 228)
    boxes = [
        (6.2, 6.8, 0.0, 7.0, 9.2, 0.9, BLACK, BLACK),      # front wheels
        (8.8, 6.8, 0.0, 9.6, 9.2, 0.9, BLACK, BLACK),      # rear wheels
        (6.0, 7.0, 0.4, 9.8, 9.0, 1.4, YEL_T, YELLOW),     # body
        (8.0, 7.1, 1.4, 9.6, 8.9, 2.6, CAB, CAB),          # cab
        (7.9, 7.0, 2.6, 9.7, 9.0, 2.9, ROOF, ROOF),        # roof
    ]
    return vehicle_dir(boxes, [([(9.8, 8.0, 0.6), (10.6, 8.0, 0.6)], BLACK)], direction)

def baggage_cart(direction):
    # A baggage cart: grey frame on small wheels, a pile of bags, a blue canopy over them; tow bar in front.
    GREY, DARK, BLACK, BLUE, BLUE_T = (150, 152, 156), (96, 98, 104), (28, 28, 28), (40, 84, 160), (64, 112, 190)
    RED, NAVY, GREEN, TAN = (176, 46, 40), (36, 44, 90), (44, 110, 60), (170, 130, 80)
    boxes = [
        (6.4, 6.9, 0.0, 7.0, 9.1, 0.6, BLACK, BLACK),
        (9.0, 6.9, 0.0, 9.6, 9.1, 0.6, BLACK, BLACK),
        (6.2, 6.9, 0.4, 9.8, 9.1, 0.8, GREY, DARK),        # frame
        (6.4, 7.1, 0.8, 7.9, 8.0, 1.9, RED, RED),          # bags
        (8.0, 7.1, 0.8, 9.6, 8.0, 1.6, NAVY, NAVY),
        (6.4, 8.0, 0.8, 8.2, 8.9, 1.5, TAN, TAN),
        (8.2, 8.0, 0.8, 9.6, 8.9, 1.8, GREEN, GREEN),
        (6.2, 6.9, 2.3, 9.8, 9.1, 2.5, BLUE_T, BLUE),      # canopy
    ]
    lines = [([(6.3, 6.95, 0.8), (6.3, 6.95, 2.3)], DARK), ([(9.7, 6.95, 0.8), (9.7, 6.95, 2.3)], DARK),
             ([(6.3, 9.05, 0.8), (6.3, 9.05, 2.3)], DARK), ([(9.7, 9.05, 0.8), (9.7, 9.05, 2.3)], DARK),
             ([(5.4, 8.0, 0.5), (6.2, 8.0, 0.5)], BLACK)]
    return vehicle_dir(boxes, lines, direction)

def container_dolly(direction):
    # A cargo dolly carrying one aircraft container (ULD): silver box, sloped on one side.
    GREY, DARK, BLACK, SILVER, SIDE = (150, 152, 156), (96, 98, 104), (28, 28, 28), (168, 172, 180), (122, 128, 140)
    boxes = [
        (6.4, 6.8, 0.0, 7.0, 9.2, 0.6, BLACK, BLACK),
        (9.0, 6.8, 0.0, 9.6, 9.2, 0.6, BLACK, BLACK),
        (6.1, 6.8, 0.4, 9.9, 9.2, 0.8, GREY, DARK),        # dolly
        (6.3, 7.0, 0.8, 9.7, 8.4, 3.0, SILVER, SIDE),      # container
        (6.3, 8.4, 0.8, 9.7, 9.0, 2.2, SILVER, SIDE),      # its sloped side
    ]
    return vehicle_dir(boxes, [([(5.3, 8.0, 0.5), (6.1, 8.0, 0.5)], BLACK)], direction)

for d_ in range(8):
    sprites.append(baggage_tug(d_))
for d_ in range(8):
    sprites.append(baggage_cart(d_))
for d_ in range(8):
    sprites.append(container_dolly(d_))
assert len(sprites) == 446, len(sprites)

def pallet_dolly(direction):
    # A cargo pallet on a dolly: boxes of different sizes under a dark net.
    GREY, DARK, BLACK, ALU = (150, 152, 156), (96, 98, 104), (28, 28, 28), (190, 192, 196)
    BROWN, KRAFT, WHITE, NET = (140, 100, 60), (184, 150, 104), (220, 220, 214), (40, 40, 44)
    boxes = [
        (6.4, 6.8, 0.0, 7.0, 9.2, 0.6, BLACK, BLACK),
        (9.0, 6.8, 0.0, 9.6, 9.2, 0.6, BLACK, BLACK),
        (6.1, 6.8, 0.4, 9.9, 9.2, 0.8, GREY, DARK),        # dolly
        (6.2, 6.9, 0.8, 9.8, 9.1, 0.95, ALU, ALU),         # pallet
        (6.4, 7.0, 0.95, 8.0, 8.1, 2.4, KRAFT, BROWN),     # boxes
        (8.0, 7.0, 0.95, 9.6, 8.0, 2.0, WHITE, WHITE),
        (6.4, 8.1, 0.95, 7.9, 9.0, 1.9, BROWN, BROWN),
        (7.9, 8.0, 0.95, 9.6, 9.0, 2.6, KRAFT, BROWN),
    ]
    lines = [([(6.4, 9.0, 1.4), (9.6, 9.0, 1.4)], NET), ([(6.4, 9.0, 2.0), (9.6, 9.0, 2.0)], NET),
             ([(8.0, 9.0, 0.95), (8.0, 9.0, 2.6)], NET), ([(5.3, 8.0, 0.5), (6.1, 8.0, 0.5)], BLACK)]
    return vehicle_dir(boxes, lines, direction)

def empty_dolly(direction):
    # An empty container dolly: a low roller bed on four small wheels.
    GREY, DARK, BLACK, ROLL = (150, 152, 156), (96, 98, 104), (28, 28, 28), (200, 200, 204)
    boxes = [
        (6.4, 6.8, 0.0, 7.0, 9.2, 0.6, BLACK, BLACK),
        (9.0, 6.8, 0.0, 9.6, 9.2, 0.6, BLACK, BLACK),
        (6.1, 6.8, 0.4, 9.9, 9.2, 0.8, GREY, DARK),
    ]
    lines = [([(6.6 + i * 0.7, 6.9, 0.85), (6.6 + i * 0.7, 9.1, 0.85)], ROLL) for i in range(5)]
    lines.append(([(5.3, 8.0, 0.5), (6.1, 8.0, 0.5)], BLACK))
    return vehicle_dir(boxes, lines, direction)

def main_deck_loader(direction, h):
    # A main-deck loader: low white chassis, scissor lift, platform at height h carrying a container.
    WHITE, WHITE_S, BLACK, GREY, SILVER, SIDE, YEL = (226, 226, 222), (190, 190, 186), (28, 28, 28), (120, 122, 128), (214, 216, 220), (176, 180, 188), (226, 172, 28)
    boxes = [
        (4.6, 6.6, 0.0, 5.4, 9.4, 0.7, BLACK, BLACK),
        (10.6, 6.6, 0.0, 11.4, 9.4, 0.7, BLACK, BLACK),
        (4.0, 6.6, 0.4, 12.0, 9.4, 1.0, WHITE, WHITE_S),   # chassis
        (11.0, 6.8, 1.0, 12.0, 9.2, 2.6, YEL, YEL),        # operator cab at the back
        (4.0, 6.6, h, 11.0, 9.4, h + 0.3, GREY, GREY),     # platform
        (5.2, 6.9, h + 0.3, 9.2, 9.1, h + 2.5, SILVER, SIDE),  # container on it
    ]
    lines = []
    if h > 1.2:
        lines += [([(4.6, 6.7, 1.0), (10.4, 6.7, h)], GREY), ([(10.4, 6.7, 1.0), (4.6, 6.7, h)], GREY),
                  ([(4.6, 9.3, 1.0), (10.4, 9.3, h)], GREY), ([(10.4, 9.3, 1.0), (4.6, 9.3, h)], GREY)]
    return vehicle_dir(boxes, lines, direction)

for d_ in range(8):
    sprites.append(pallet_dolly(d_))
for d_ in range(8):
    sprites.append(empty_dolly(d_))
for h_ in (1.0, 2.4, 3.8):
    for d_ in range(8):
        sprites.append(main_deck_loader(d_, h_))
assert len(sprites) == 486, len(sprites)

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
