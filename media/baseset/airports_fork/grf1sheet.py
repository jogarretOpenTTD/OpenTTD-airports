"""Decode a GRF container v1 file and draw all 8bpp real sprites on a numbered sheet.
Usage: grf1sheet.py <grf> <palettes.h> <out.png> [pickle out]"""
import re, struct, sys, pickle
from PIL import Image, ImageDraw
grf, palh, out = sys.argv[1:4]
src = open(palh).read(); st = src.index('static const Palette _palette')
pal = [(0, 0, 0)] + [tuple(map(int, m)) for m in re.findall(r'M\(\s*(\d+),\s*(\d+),\s*(\d+)\)', src[st:])][:255]
d = open(grf, 'rb').read(); p = 0; idx = 0; sprites = []
def decomp(buf, n):
    o = bytearray(); i = 0
    while len(o) < n:
        c = buf[i]; i += 1
        if c < 0x80:
            c = c or 0x80; o += buf[i:i + c]; i += c
        else:
            ln = -((c - 256) >> 3)
            off = ((c & 7) << 8) | buf[i]; i += 1
            for _ in range(ln): o.append(o[-off])
    return bytes(o[:n]), i
while p + 2 < len(d):
    size = struct.unpack_from('<H', d, p)[0]; p += 2
    if size == 0: break
    info = d[p]; p += 1
    if info == 0xFF:
        p += size; idx += 1; continue
    h = d[p]; w, xo, yo = struct.unpack_from('<Hhh', d, p + 1); p += 7
    raw, used = decomp(d[p:], w * h if info & 0x02 else size - 8)
    p += used
    if info & 0x08:
        px = bytearray(w * h)
        for y in range(h):
            q = struct.unpack_from('<H', raw, y * 2)[0]
            while q + 1 < len(raw):
                code = raw[q]; skip = raw[q + 1]; q += 2
                ln = code & 0x7F
                px[y * w + skip:y * w + skip + ln] = raw[q:q + ln]; q += ln
                if code & 0x80: break
        raw = bytes(px)
    if len(raw) >= w * h and w * h > 0:
        sprites.append((idx, w, h, xo, yo, raw[:w * h]))
    idx += 1
print(len(sprites), 'plain sprites,', idx, 'records')
if len(sys.argv) > 4: pickle.dump(sprites, open(sys.argv[4], 'wb'))
cell = 72; cols = 24; rows = (len(sprites) + cols - 1) // cols
img = Image.new('RGB', (cols * cell, rows * cell), (40, 40, 40)); dr = ImageDraw.Draw(img)
for k, (i, w, h, xo, yo, raw) in enumerate(sprites):
    im = Image.new('P', (w, h)); im.putpalette([c for t in pal for c in t]); im.putdata(raw)
    im = im.convert('RGBA'); a = Image.new('L', (w, h)); a.putdata([0 if b == 0 else 255 for b in raw]); im.putalpha(a)
    im.thumbnail((cell - 4, cell - 14))
    x, y = (k % cols) * cell, (k // cols) * cell
    img.paste(im, (x + 2, y + 12), im); dr.text((x + 2, y), str(i), fill=(255, 255, 0))
img.save(out)
