"""Draws the LiveArea pictures (icon, background, start button) for the Vita.
The Vita wants 8-bit palette PNGs, so every picture is converted at the end.
Run:  python3 tools/make_icons.py   (needs Pillow)"""
from PIL import Image, ImageDraw, ImageFont
import math, os

OUT = os.path.join(os.path.dirname(__file__), "..", "sce_sys")

def sky(w, h, top, bottom):
    img = Image.new("RGB", (w, h))
    d = ImageDraw.Draw(img)
    for y in range(h):
        t = y / (h - 1)
        d.line([(0, y), (w, y)], fill=tuple(int(a + (b - a) * t) for a, b in zip(top, bottom)))
    return img

def hills(d, w, h, base, amp, col, seed):
    pts = [(0, h)]
    for x in range(0, w + 8, 8):
        y = base - amp * (0.5 + 0.3 * math.sin(x / w * 7 + seed) + 0.2 * math.sin(x / w * 17 + seed * 3))
        pts.append((x, y))
    pts.append((w, h))
    d.polygon(pts, fill=col)

def a10(d, cx, cy, s, body=(120, 128, 134), dark=(80, 88, 96)):
    """top view of an A-10, nose up: straight wing, two engines on the back, twin tails"""
    P = lambda pts, c: d.polygon([(cx + x * s, cy + y * s) for x, y in pts], fill=c)
    P([(-17, -1), (17, -1), (17, 4), (-17, 4)], body)                         # wing
    P([(-17, -1), (-19, 0), (-19, 3), (-17, 4)], dark)
    P([(17, -1), (19, 0), (19, 3), (17, 4)], dark)
    P([(-1.6, -16), (1.6, -16), (2.2, -8), (2, 16), (-2, 16), (-2.2, -8)], body)  # body
    P([(-0.3, -19), (0.3, -19), (0.3, -16), (-0.3, -16)], (40, 40, 40))       # gun
    P([(-1.1, -12), (1.1, -12), (1.1, -8), (-1.1, -8)], (70, 110, 150))       # canopy
    for side in (-1, 1):
        P([(side * 2.0, 6), (side * 5.0, 6), (side * 5.0, 12), (side * 2.0, 12)], dark)   # engine
        P([(side * 2.6, 5.5), (side * 4.4, 5.5), (side * 4.4, 6.4), (side * 2.6, 6.4)], (30, 30, 30))
    P([(-8, 14), (8, 14), (8, 17), (-8, 17)], body)                           # tail plane
    P([(-8.6, 12.5), (-7.4, 12.5), (-7.4, 18), (-8.6, 18)], dark)
    P([(7.4, 12.5), (8.6, 12.5), (8.6, 18), (7.4, 18)], dark)

def font(size):
    for f in ["/usr/share/fonts/truetype/dejavu/DejaVuSans-Bold.ttf", "/usr/share/fonts/dejavu/DejaVuSans-Bold.ttf"]:
        if os.path.exists(f):
            return ImageFont.truetype(f, size)
    return ImageFont.load_default()

def save(img, path):
    os.makedirs(os.path.dirname(path), exist_ok=True)
    img.convert("RGB").quantize(colors=255, method=Image.Quantize.MEDIANCUT).save(path, optimize=True)

# icon 128x128
ic = sky(128, 128, (70, 105, 140), (190, 175, 140))
d = ImageDraw.Draw(ic)
hills(d, 128, 128, 120, 24, (92, 110, 70), 1.0)
a10(d, 64, 54, 2.6)
d.text((64, 110), "A-10", font=font(24), fill=(255, 255, 255), anchor="mm", stroke_width=2, stroke_fill=(30, 40, 30))
save(ic, os.path.join(OUT, "icon0.png"))

# LiveArea background 840x500
bg = sky(840, 500, (60, 95, 135), (205, 185, 150))
d = ImageDraw.Draw(bg)
hills(d, 840, 500, 470, 120, (110, 125, 90), 2.0)
hills(d, 840, 500, 500, 70, (80, 98, 62), 4.0)
a10(d, 560, 210, 7.5)
d.text((70, 90), "WARTHOG", font=font(78), fill=(255, 255, 255), anchor="lm", stroke_width=3, stroke_fill=(30, 40, 30))
d.text((74, 160), "A-10 flight sim for PS Vita", font=font(30), fill=(235, 240, 230), anchor="lm", stroke_width=2, stroke_fill=(30, 40, 30))
save(bg, os.path.join(OUT, "livearea", "contents", "bg.png"))

# start button 280x158
st = sky(280, 158, (60, 95, 135), (150, 140, 110))
d = ImageDraw.Draw(st)
a10(d, 205, 79, 3.2)
d.text((20, 79), "FLY", font=font(46), fill=(255, 255, 255), anchor="lm", stroke_width=3, stroke_fill=(30, 40, 30))
save(st, os.path.join(OUT, "livearea", "contents", "startup.png"))
