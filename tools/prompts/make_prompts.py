#!/usr/bin/env python3
"""Button prompts for other controllers.

The game draws its button prompts from three images. This script takes their hi-res versions from
textures_hd/ and writes copies with the PlayStation symbols painted over by letter buttons, one set per
controller style, into textures_prompts/<style>/ (same file names, so the game finds them by content hash).
The game uses a set when started with PS2X_PROMPTS=<style> (launcher / in-game panel: "Button prompts").

Buttons are matched by position, the way the pad is read: Cross is the bottom face button, Circle the right one.
    xbox:    A B X Y, LB/LT/RB/RT, View / Menu
    switch:  B A Y X, L/ZL/R/ZR, - / +
The symbols are drawn here from plain shapes and a system font; the output contains game art and stays on the PC.

usage: make_prompts.py [game folder]      (needs Pillow and the DejaVu Sans Bold font)
"""
import sys
from pathlib import Path
from PIL import Image, ImageDraw, ImageFont

ROOT = Path(sys.argv[1]) if len(sys.argv) > 1 else Path(__file__).resolve().parents[2]
FONTS = ["/usr/share/fonts/truetype/dejavu/DejaVuSans-Bold.ttf", "/usr/share/fonts/dejavu-sans-fonts/DejaVuSans-Bold.ttf",
         "/usr/share/fonts/TTF/DejaVuSans-Bold.ttf", "/usr/share/fonts/liberation-sans/LiberationSans-Bold.ttf",
         "/usr/share/fonts/google-noto/NotoSans-Bold.ttf"]
FONT = next((f for f in FONTS if Path(f).exists()), None)
if FONT is None:
    sys.exit("no bold sans font found (looked for DejaVu Sans Bold, Liberation Sans Bold, Noto Sans Bold)")
SS = 4  # drawn at 4x and shrunk, for smooth edges

ATLAS = "128x128_be5e13b0260e35b8.png"   # all buttons (tutorial, controls)
BAR = "256x256_0e92ad09faa624cb.png"     # menu bar: HELP / SELECT / BACK / CONTINUE ...
TAP = "128x64_c6a40c3886393ae0.png"      # "tap any button" and L1

# Centres measured in the 4x images (pixels).
FACE_ATLAS = {"cross": (64, 48), "triangle": (192, 50), "square": (320, 50), "circle": (448, 48)}
FACE_BAR = [("square", 40, 398), ("cross", 347, 396), ("triangle", 747, 398), ("cross", 40, 473), ("cross", 543, 473),
            ("circle", 40, 548), ("cross", 40, 781), ("cross", 331, 781)]
SHOULDER_CELLS = {"l1": (0, 98, 128, 198), "l2": (128, 98, 256, 198), "r1": (256, 98, 384, 198), "r2": (384, 98, 512, 198)}
SELECT_CELL, START_CELL = (270, 216, 370, 288), (398, 216, 500, 288)

STYLES = {
    "xbox": {
        "face": {"cross": ("A", (112, 214, 64)), "circle": ("B", (242, 72, 62)), "square": ("X", (70, 150, 250)), "triangle": ("Y", (245, 198, 50))},
        "shoulder": {"l1": "LB", "l2": "LT", "r1": "RB", "r2": "RT"},
        "select": "view", "start": "menu",
    },
    "switch": {
        "face": {"cross": ("B", (240, 240, 240)), "circle": ("A", (240, 240, 240)), "square": ("Y", (240, 240, 240)), "triangle": ("X", (240, 240, 240))},
        "shoulder": {"l1": "L", "l2": "ZL", "r1": "R", "r2": "ZR"},
        "select": "minus", "start": "plus",
    },
}


def clear(img, box):
    img.paste((0, 0, 0, 0), box)


def clear_disc(img, cx, cy, r):
    mask = Image.new("L", img.size, 0)
    ImageDraw.Draw(mask).ellipse((cx - r, cy - r, cx + r, cy + r), fill=255)
    img.paste((0, 0, 0, 0), (0, 0), mask)


def centred_text(draw, cx, cy, text, size, fill):
    font = ImageFont.truetype(FONT, size)
    l, t, r, b = draw.textbbox((0, 0), text, font=font)
    draw.text((cx - (l + r) / 2, cy - (t + b) / 2), text, font=font, fill=fill)


def disc(r, draw_inside):
    """A dark button of radius r with whatever draw_inside puts on it."""
    n = (2 * r + 4) * SS
    im = Image.new("RGBA", (n, n), (0, 0, 0, 0))
    d = ImageDraw.Draw(im)
    c = n / 2
    R = r * SS
    d.ellipse((c - R, c - R, c + R, c + R), fill=(8, 8, 10, 255))
    d.ellipse((c - R * 0.86, c - R * 0.86, c + R * 0.86, c + R * 0.86), fill=(44, 46, 52, 255))
    d.ellipse((c - R * 0.80, c - R * 0.80 + R * 0.05, c + R * 0.80, c + R * 0.80 + R * 0.05), fill=(26, 27, 31, 255))
    draw_inside(d, c, R)
    return im.resize((n // SS, n // SS), Image.LANCZOS)


def face(letter, colour, r=36):
    return disc(r, lambda d, c, R: centred_text(d, c, c + R * 0.02, letter, int(R * 1.22), colour + (255,)))


def small(kind, r=30):
    def inside(d, c, R):
        w = (235, 235, 238, 255)
        t = R * 0.16
        if kind == "menu":       # three lines
            for k in (-1, 0, 1):
                d.rounded_rectangle((c - R * 0.48, c + k * R * 0.34 - t / 2, c + R * 0.48, c + k * R * 0.34 + t / 2), radius=t / 2, fill=w)
        elif kind == "view":     # two overlapping windows
            d.rectangle((c - R * 0.50, c - R * 0.42, c + R * 0.18, c + R * 0.14), outline=w, width=int(t))
            d.rectangle((c - R * 0.18, c - R * 0.14, c + R * 0.50, c + R * 0.42), fill=(26, 27, 31, 255), outline=w, width=int(t))
        else:                    # minus / plus
            d.rounded_rectangle((c - R * 0.50, c - t * 0.7, c + R * 0.50, c + t * 0.7), radius=t / 2, fill=w)
            if kind == "plus":
                d.rounded_rectangle((c - t * 0.7, c - R * 0.50, c + t * 0.7, c + R * 0.50), radius=t / 2, fill=w)
    return disc(r, inside)


def pill(label, w, h, glow=False):
    """A shoulder button: grey rounded bar with a white label."""
    n = ((w + 8) * SS, (h + 8) * SS)
    im = Image.new("RGBA", n, (0, 0, 0, 0))
    d = ImageDraw.Draw(im)
    x0, y0, x1, y1 = 4 * SS, 4 * SS, (w + 4) * SS, (h + 4) * SS
    rad = 12 * SS
    if glow:
        d.rounded_rectangle((x0 - 3 * SS, y0 - 3 * SS, x1 + 3 * SS, y1 + 3 * SS), radius=rad + 3 * SS, fill=(255, 255, 255, 150))
    d.rounded_rectangle((x0, y0, x1, y1), radius=rad, fill=(14, 14, 16, 255))
    d.rounded_rectangle((x0 + 3 * SS, y0 + 3 * SS, x1 - 3 * SS, y1 - 3 * SS), radius=rad - 3 * SS, fill=(96, 98, 104, 255))
    d.rounded_rectangle((x0 + 3 * SS, y0 + 9 * SS, x1 - 3 * SS, y1 - 3 * SS), radius=rad - 3 * SS, fill=(66, 68, 74, 255))
    cx, cy = (x0 + x1) / 2, (y0 + y1) / 2
    size = int(34 * SS)
    centred_text(d, cx + 2 * SS, cy + 2 * SS, label, size, (0, 0, 0, 255))
    centred_text(d, cx, cy, label, size, (245, 245, 248, 255))
    return im.resize((n[0] // SS, n[1] // SS), Image.LANCZOS)


def put(img, piece, cx, cy):
    img.alpha_composite(piece, (int(round(cx - piece.width / 2)), int(round(cy - piece.height / 2))))


def build(style, spec, src, out):
    out.mkdir(parents=True, exist_ok=True)
    # all-buttons image
    a = Image.open(src / ATLAS).convert("RGBA")
    if a.size != (512, 512):
        sys.exit(f"{ATLAS}: expected the 512x512 hi-res image, found {a.size}")
    for name, (cx, cy) in FACE_ATLAS.items():
        clear_disc(a, cx, cy, 40)
        put(a, face(*spec["face"][name]), cx, cy)
    for name, cell in SHOULDER_CELLS.items():
        clear(a, cell)
        trigger = name.endswith("2")
        put(a, pill(spec["shoulder"][name], 116, 80 if trigger else 52), (cell[0] + cell[2]) / 2, 146)
    for cell, kind in ((SELECT_CELL, spec["select"]), (START_CELL, spec["start"])):
        clear(a, cell)
        put(a, small(kind), (cell[0] + cell[2]) / 2, (cell[1] + cell[3]) / 2)
    a.save(out / ATLAS)
    # menu bar
    b = Image.open(src / BAR).convert("RGBA")
    if b.size != (1024, 1024):
        sys.exit(f"{BAR}: expected the 1024x1024 hi-res image, found {b.size}")
    for name, cx, cy in FACE_BAR:
        clear_disc(b, cx, cy, 39)
        put(b, face(*spec["face"][name], r=35), cx, cy)
    b.save(out / BAR)
    # tap any button: the two L1 labels
    t = Image.open(src / TAP).convert("RGBA")
    if t.size != (512, 256):
        sys.exit(f"{TAP}: expected the 512x256 hi-res image, found {t.size}")
    clear(t, (0, 170, 130, 242))
    put(t, pill(spec["shoulder"]["l1"], 116, 50), 64, 206)
    clear(t, (131, 168, 254, 242))
    put(t, pill(spec["shoulder"]["l1"], 104, 46, glow=True), 192, 205)
    t.save(out / TAP)
    print(f"[prompts] {style}: 3 images written to {out}")


def main():
    src = ROOT / "textures_hd"
    missing = [n for n in (ATLAS, BAR, TAP) if not (src / n).exists()]
    if missing:
        sys.exit("hi-res images not found in textures_hd/ (capture the menus and upscale first): " + ", ".join(missing))
    for style, spec in STYLES.items():
        build(style, spec, src, ROOT / "textures_prompts" / style)


if __name__ == "__main__":
    main()
