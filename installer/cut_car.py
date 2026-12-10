# -*- coding: utf-8 -*-
"""Remove the flat background of the car picture: flood fill from the border, then soften the edge.

The background is one flat colour (249,249,249). A flood fill from the picture's border removes it without
touching the light areas inside the car (headlights, window highlights), which the dark outline keeps enclosed.
The 1-2 px ring next to the removed area is anti-aliased against the background: its alpha is scaled by how far
it is from the background colour, so the edge does not show a light halo on a dark window.
"""
from collections import deque

from PIL import Image, ImageFilter

SRC = (r"C:\Users\lanbo\.minimax\v2\assets\2026\12\08"
       r"\12-53-35-160-asset_20261208-125335-160_6ca9940b0633_4ff6691b-image.png")
OUT = r"C:\Users\lanbo\Desktop\BMW NBT\analysis\fbab094a_src\installer\ui_assets\car.png"

im = Image.open(SRC).convert("RGBA")
w, h = im.size
px = im.load()
BG = (249, 249, 249)
TOL = 14                      # how close to the background still counts as background


def is_bg(p):
    return abs(p[0] - BG[0]) <= TOL and abs(p[1] - BG[1]) <= TOL and abs(p[2] - BG[2]) <= TOL


# ---- 1. flood fill from every border pixel ---------------------------------
seen = bytearray(w * h)
todo = deque()
for x in range(w):
    for y in (0, h - 1):
        todo.append((x, y))
for y in range(h):
    for x in (0, w - 1):
        todo.append((x, y))
removed = 0
while todo:
    x, y = todo.popleft()
    i = y * w + x
    if seen[i] or not is_bg(px[x, y]):
        continue
    seen[i] = 1
    px[x, y] = (BG[0], BG[1], BG[2], 0)
    removed += 1
    if x > 0:
        todo.append((x - 1, y))
    if x < w - 1:
        todo.append((x + 1, y))
    if y > 0:
        todo.append((x, y - 1))
    if y < h - 1:
        todo.append((x, y + 1))
print("flood fill removed %d px (%.1f%% of the picture)" % (removed, 100.0 * removed / (w * h)))

# ---- 2. soften the ring next to the removed area ----------------------------
# a pixel next to transparency is a blend of the car colour and the background: alpha = how far it is from the bg
ring = 0
for y in range(1, h - 1):
    for x in range(1, w - 1):
        if px[x, y][3] == 0:
            continue
        near = (px[x - 1, y][3] == 0 or px[x + 1, y][3] == 0 or px[x, y - 1][3] == 0 or px[x, y + 1][3] == 0)
        if not near:
            continue
        p = px[x, y]
        d = max(abs(p[0] - BG[0]), abs(p[1] - BG[1]), abs(p[2] - BG[2]))
        a = int(min(255, max(0, (d - 4) * 255 // 60)))
        if a < p[3]:
            px[x, y] = (p[0], p[1], p[2], a)
            ring += 1
print("edge pixels softened:", ring)

# ---- 3. crop to the car, with a little air around it ------------------------
box = im.getbbox()
print("car bounding box:", box)
pad = 6
box = (max(0, box[0] - pad), max(0, box[1] - pad), min(w, box[2] + pad), min(h, box[3] + pad))
out = im.crop(box)
print("cropped to:", out.size)

import os
os.makedirs(os.path.dirname(OUT), exist_ok=True)
out.save(OUT, "PNG", optimize=True)
print("saved:", OUT, out.size, "%.0f KB" % (os.path.getsize(OUT) / 1024))

# a preview on the dark window colour, to judge the edge
dark = Image.new("RGBA", out.size, (16, 19, 24, 255))
dark.alpha_composite(out)
dark.convert("RGB").save(OUT.replace(".png", "_on_dark.png"), "PNG")
print("preview:", OUT.replace(".png", "_on_dark.png"))
