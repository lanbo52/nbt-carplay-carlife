# -*- coding: utf-8 -*-
"""The installer's icon: the car on a white tile, in every size Windows asks for.

The picture is wide (512x218), so it sits on a square tile. White, rounded like the other Windows 11 icons, with a
thin grey edge so the tile does not melt into a light taskbar.
"""
import os
from pathlib import Path

from PIL import Image, ImageDraw

SRC = (r"C:\Users\lanbo\.minimax\v2\assets\2026\12\08"
       r"\13-41-34-071-asset_20261208-134134-071_df8ba960b984_8b337566-9bbef55a-60c3-48b3-bfdf-a62e7dba4dca.png")
ASSETS = Path(r"C:\Users\lanbo\Desktop\BMW NBT\analysis\fbab094a_src\installer\ui_assets")
ICO = ASSETS / "car.ico"
PREVIEW = ASSETS / "car_icon_preview.png"
SHEET = ASSETS / "car_icon_sizes.png"

WHITE = (255, 255, 255, 255)
EDGE = (208, 215, 222, 255)

S = 512
RADIUS = 104
PAD = 26

car = Image.open(SRC).convert("RGBA")
print("source:", car.size)
target_w = S - 2 * PAD
target_h = round(car.size[1] * target_w / car.size[0])
car = car.resize((target_w, target_h), Image.LANCZOS)
print("car on the tile: %dx%d" % car.size)

tile = Image.new("RGBA", (S, S), (0, 0, 0, 0))
d = ImageDraw.Draw(tile)
d.rounded_rectangle([0, 0, S - 1, S - 1], radius=RADIUS, fill=WHITE, outline=EDGE, width=6)

master = Image.new("RGBA", (S, S), (0, 0, 0, 0))
master.alpha_composite(tile)
master.alpha_composite(car, ((S - target_w) // 2, (S - target_h) // 2))
master.save(PREVIEW, "PNG")
print("preview:", PREVIEW)

sizes = [(16, 16), (24, 24), (32, 32), (48, 48), (64, 64), (128, 128), (256, 256)]
master.save(ICO, format="ICO", sizes=sizes)
print("icon:", ICO, "%.0f KB" % (os.path.getsize(ICO) / 1024))

check = Image.open(ICO)
print("sizes in the .ico:", sorted(check.info.get("sizes", [])))

# the small sizes on a light and on a dark strip, the way the taskbar and a dark desktop show them
w = 16 + 32 + 48 + 64 + 128 + 6 * 14 + 20
sheet = Image.new("RGB", (w, 180), (0, 0, 0))
sheet.paste(Image.new("RGB", (w, 90), (243, 243, 243)), (0, 0))
sheet.paste(Image.new("RGB", (w, 90), (32, 34, 38)), (0, 90))
x = 10
for size in [(16, 16), (32, 32), (48, 48), (64, 64), (128, 128)]:
    im = check.ico.getimage(size)
    sheet.paste(im, (x, 45 - size[1] // 2), im)
    sheet.paste(im, (x, 135 - size[1] // 2), im)
    x += size[0] + 14
sheet.save(SHEET, "PNG")
print("size sheet:", SHEET)
