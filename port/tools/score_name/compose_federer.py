# "R. FEDERER" scoreboard image (128x16 DXT3) built from letters of other players' ScoreName.dds (same font).
#   python -I compose_federer.py <folder with Robredo.dds, KoenigX.dds, Baretto.dds, Gambill.dds> <header.dds> <out.dds>
import os, site, sys
sys.path.append(site.getusersitepackages())
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import glyphs as gm
from PIL import Image
import dxt3

SRC = sys.argv[1]
gm.load = lambda n: Image.open(os.path.join(SRC, n + '.dds')).convert('RGBA')
U = {}


def glyph(n, ws, we):
    if n not in U:
        U[n] = gm.unshear(gm.load(n))
    pu = U[n].load()
    g = Image.new('RGBA', (we + 3 - ws, 16), (0, 0, 0, 0))
    pg = g.load()
    for x in range(ws, we + 3):
        for y in range(16):
            p = pu[x, y]
            if x >= we and gm.white(p):
                continue
            pg[x - ws, y] = p
    return g, we - ws


G = {'R': ('Robredo', 52, 62), '.': ('Gambill', 49, 52), 'F': ('KoenigX', 39, 48), 'D': ('Baretto', 40, 51),
     'E': ('Baretto', 52, 61)}
SEQ = ['R', 3, '.', 6, 'F', 1, 'E', 1, 'D', 1, 'E', 1, 'R', 1, 'E', 1, 'R']
gl = {k: glyph(*v) for k, v in G.items()}
total = sum(s if isinstance(s, int) else gl[s][1] for s in SEQ)
x = 130 - total
u = Image.new('RGBA', (140, 16), (0, 0, 0, 0))
for s in SEQ:
    if isinstance(s, int):
        x += s
        continue
    img, w = gl[s]
    u.alpha_composite(img, (x, 0))
    x += w
out = gm.reshear(u).crop((0, 0, 128, 16))
out.save(sys.argv[3].replace('.dds', '.png'))
open(sys.argv[3], 'wb').write(dxt3.encode(out, open(sys.argv[2], 'rb').read()[:128]))
