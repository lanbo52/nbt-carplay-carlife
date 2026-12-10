# -*- coding: utf-8 -*-
"""Regenerate the car sizes for the real window: the display is 1440x900 physical at 200 %, so the window has
about 700x430 logical pixels. The picture is the top band of the window, 300 logical wide at 100 %."""
import os
from pathlib import Path

from PIL import Image

SRC = Path(r"C:\Users\lanbo\Desktop\BMW NBT\analysis\fbab094a_src\installer\ui_assets\car.png")
OUT = SRC.parent
im = Image.open(SRC).convert("RGBA")
print("source:", im.size)
base_w = 396
for pct in (100, 125, 150, 175, 200):
    w = round(base_w * pct / 100)
    h = round(im.size[1] * w / im.size[0])
    out = im.resize((w, h), Image.LANCZOS)
    name = OUT / ("car_%d.png" % pct)
    out.save(name, "PNG", optimize=True)
    print("  %-14s %4dx%-4d %5.0f KB" % (name.name, w, h, os.path.getsize(name) / 1024))

