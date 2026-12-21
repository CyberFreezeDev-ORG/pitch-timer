"""Draws res/app.ico: a deep purple flat-top hexagon (the same shape as the
timer's buttons) with a stopwatch ring, the lilac part showing time left.
Run once; the .ico is checked in."""
import math
from pathlib import Path
from PIL import Image, ImageDraw

S = 1024
img = Image.new("RGBA", (S, S), (0, 0, 0, 0))
d = ImageDraw.Draw(img)

# Flat-top hexagon, as wide as the canvas allows.
R = 500
c = S / 2
hexagon = [(c + R * math.cos(math.radians(a)), c + R * math.sin(math.radians(a))) for a in range(0, 360, 60)]
d.polygon(hexagon, fill=(0x1E, 0x10, 0x30, 255))

# Stopwatch: ring, crown, hand.
cx, cy, r, w = c, c + 40, 270, 84
box = (cx - r, cy - r, cx + r, cy + r)
d.arc(box, 0, 360, fill=(0x6B, 0x4A, 0x9E, 255), width=w)
d.arc(box, -90, 160, fill=(0xBF, 0x94, 0xFF, 255), width=w)
ink = (0xEE, 0xE6, 0xFF, 255)
d.rectangle((cx - 56, cy - r - 70, cx + 56, cy - r - 14), fill=ink)                       # crown
hx, hy = cx + 190 * math.cos(math.radians(160)), cy + 190 * math.sin(math.radians(160))
d.line((cx, cy, hx, hy), fill=ink, width=64)                                               # hand
d.ellipse((cx - 58, cy - 58, cx + 58, cy + 58), fill=ink)

out = Path(__file__).resolve().parent.parent / "res" / "app.ico"
img.save(out, sizes=[(16, 16), (20, 20), (24, 24), (32, 32), (40, 40), (48, 48), (64, 64), (256, 256)])
img.resize((256, 256), Image.LANCZOS).save(out.with_suffix(".png"))
print(out)
