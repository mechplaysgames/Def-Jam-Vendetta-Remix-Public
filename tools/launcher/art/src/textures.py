"""Draws the painted things in the launcher's arena: the wall mural, the ring mat and apron, the belt's relief and
the fight poster. All of it is our own artwork, lettered with the launcher's OFL fonts; nothing comes from the game.

    python3 textures.py <output folder>        (needs Pillow and numpy)
"""
import math, os, random, sys
import numpy as np
from PIL import Image, ImageChops, ImageDraw, ImageFilter, ImageFont

OUT = sys.argv[1]
os.makedirs(OUT, exist_ok=True)
FONTS = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..', 'fonts')
TAG = os.path.join(FONTS, 'SedgwickAveDisplay-Regular.ttf')
BLOCK = os.path.join(FONTS, 'BarlowCondensed-ExtraBoldItalic.ttf')
random.seed(7)
rng = np.random.default_rng(7)


def font(path, size):
    return ImageFont.truetype(path, size)


def noise(w, h, cell):
    """Smooth noise, 0 to 255."""
    small = Image.fromarray(rng.integers(0, 256, (max(2, h // cell), max(2, w // cell)), dtype=np.uint8))
    return small.resize((w, h), Image.BICUBIC)


def fit(path, text, width):
    size = 100
    box = font(path, size).getbbox(text)
    return font(path, int(size * width / (box[2] - box[0])))


def grow(mask, r):
    """The mask made r pixels fatter (worked out at a quarter of the size)."""
    w, h = mask.size
    m = mask.resize((w // 4, h // 4), Image.BILINEAR).filter(ImageFilter.MaxFilter(2 * max(1, r // 4) + 1))
    return m.resize((w, h), Image.BICUBIC).point(lambda v: 255 if v > 127 else v * 2)


def mural():
    w, h = 3072, 1280
    f = fit(TAG, "BLAZIN'", 2350)
    box = f.getbbox("BLAZIN'")
    letters = Image.new('L', (w, h), 0)
    ImageDraw.Draw(letters).text(((w - box[2] - box[0]) // 2, (h - box[3] - box[1]) // 2 - 20), "BLAZIN'", font=f, fill=255)
    letters = letters.rotate(3.5, Image.BICUBIC)
    outline, halo = grow(letters, 28), grow(letters, 60)
    shadow = Image.new('L', (w, h), 0)
    for i in range(0, 56, 6):
        shadow = ImageChops.lighter(shadow, ImageChops.offset(outline, i, i))
    # paint runs from the lower edges of the letters
    runs = ImageDraw.Draw(outline)
    solid = np.asarray(outline)
    for _ in range(26):
        x = random.randrange(360, w - 360)
        col = np.nonzero(solid[:, x] > 200)[0]
        if len(col):
            y, n, r = int(col[-1]), random.randrange(40, 210), random.randrange(4, 8)
            runs.line([(x, y - 8), (x, y + n)], fill=255, width=r)
            runs.ellipse([x - r, y + n - r, x + r, y + n + r], fill=255)
    out = Image.new('RGBA', (w, h), (0, 0, 0, 0))
    mist = halo.resize((w // 8, h // 8)).filter(ImageFilter.GaussianBlur(14)).resize((w, h), Image.BICUBIC)
    out.paste(Image.new('RGB', (w, h), (120, 12, 20)), (0, 0), mist.point(lambda v: int(v * 0.75)))
    out.putalpha(mist.point(lambda v: int(v * 0.75)))

    def lay(colour, mask):
        layer = colour if isinstance(colour, Image.Image) else Image.new('RGB', (w, h), colour)
        layer = layer.convert('RGBA')
        layer.putalpha(mask)
        out.alpha_composite(layer)
    lay((14, 10, 12), shadow)
    lay((236, 226, 208), halo.point(lambda v: 0 if v < 128 else 235))
    lay((14, 10, 12), outline)
    ramp = Image.linear_gradient('L').resize((w, h)).point(lambda v: max(0, min(255, int((v - 60) * 1.9))))
    fill = Image.composite(Image.new('RGB', (w, h), (196, 16, 26)), Image.new('RGB', (w, h), (255, 168, 38)), ramp)
    lay(fill, letters)
    shine = ImageChops.subtract(letters, ImageChops.offset(letters, 9, 11))
    lay((255, 240, 205), shine)
    # worn paint: the bricks show through here and there
    wear = noise(w, h, 9).point(lambda v: 255 if v > 58 else 120)
    out.putalpha(ImageChops.multiply(out.getchannel('A'), wear))
    out.save(os.path.join(OUT, 'mural.png'))


def tags():
    """Small tags for the side wall."""
    w, h = 2048, 1024
    out = Image.new('RGBA', (w, h), (0, 0, 0, 0))
    for text, x, y, size, angle, colour in (('remix', 160, 520, 260, 8, (210, 205, 200)), ('riot', 1050, 140, 300, -6, (170, 20, 28)),
                                            ('no mercy', 980, 640, 210, 4, (214, 150, 40)), ('2003', 220, 130, 230, -4, (60, 110, 150))):
        t = Image.new('L', (w, h), 0)
        ImageDraw.Draw(t).text((x, y), text, font=font(TAG, size), fill=235)
        t = t.rotate(angle, Image.BICUBIC, center=(x, y)).filter(ImageFilter.GaussianBlur(1.5))
        layer = Image.new('RGBA', (w, h), colour + (0,))
        layer.putalpha(t)
        out.alpha_composite(layer)
    out.save(os.path.join(OUT, 'tags.png'))


def mat():
    n = 2048
    im = Image.new('RGB', (n, n), (150, 146, 142))
    d = ImageDraw.Draw(im)
    c = n // 2
    red, ink = (128, 14, 20), (22, 19, 21)
    d.ellipse([c - 620, c - 620, c + 620, c + 620], fill=ink)
    d.ellipse([c - 585, c - 585, c + 585, c + 585], fill=red)
    d.ellipse([c - 560, c - 560, c + 560, c + 560], fill=ink)
    f = fit(TAG, 'VENDETTA', 1500)
    box = f.getbbox('VENDETTA')
    x, y = c - (box[0] + box[2]) // 2, c - (box[1] + box[3]) // 2
    d.text((x, y), 'VENDETTA', font=f, fill=(226, 220, 210), stroke_width=26, stroke_fill=ink)
    f = font(BLOCK, 190)
    d.text((c - f.getlength('REMIX') / 2, c + 230), 'REMIX', font=f, fill=(226, 220, 210))
    # scuffs, boot marks and stains
    marks = Image.new('L', (n, n), 0)
    m = ImageDraw.Draw(marks)
    for _ in range(420):
        x, y, a, r = random.random() * n, random.random() * n, random.random() * 6.3, random.randrange(20, 120)
        m.line([(x, y), (x + r * math.cos(a), y + r * math.sin(a))], fill=random.randrange(20, 80), width=random.randrange(2, 9))
    marks = marks.filter(ImageFilter.GaussianBlur(2))
    im = Image.composite(Image.new('RGB', (n, n), (40, 36, 36)), im, marks)
    im = ImageChops.multiply(im, Image.merge('RGB', [noise(n, n, 90).point(lambda v: 205 + v // 5)] * 3))
    im.save(os.path.join(OUT, 'mat.png'))


def apron():
    w, h = 3072, 512
    im = Image.new('RGB', (w, h), (13, 11, 13))
    d = ImageDraw.Draw(im)
    d.rectangle([0, 0, w, 26], fill=(150, 14, 22))
    f = font(BLOCK, 330)
    t1, t2 = 'VENDETTA', 'REMIX'
    gap, total = 90, f.getlength(t1) + 90 + f.getlength(t2)
    x = (w - total) / 2
    d.text((x, 62), t1, font=f, fill=(228, 222, 214))
    d.text((x + f.getlength(t1) + gap, 62), t2, font=f, fill=(196, 18, 28))
    im.save(os.path.join(OUT, 'apron.png'))


def belt():
    """Height map of the belt's middle plate: light is high."""
    n = 1024
    s = Image.new('L', (n, n), 0)
    d = ImageDraw.Draw(s)
    c = n // 2
    d.ellipse([12, 12, n - 12, n - 12], fill=120)
    d.ellipse([44, 44, n - 44, n - 44], fill=70)
    for i in range(48):                                  # beads round the rim
        a = i * math.tau / 48
        x, y = c + 478 * math.cos(a), c + 478 * math.sin(a)
        d.ellipse([x - 15, y - 15, x + 15, y + 15], fill=190)
    for i in range(36):                                  # rays
        a = i * math.tau / 36
        d.polygon([(c + 440 * math.cos(a + k * 0.05), c + 440 * math.sin(a + k * 0.05)) for k in (-1, 1)] + [(c, c)], fill=100)
    d.ellipse([c - 300, c - 300, c + 300, c + 300], fill=60)
    d.ellipse([c - 285, c - 285, c + 285, c + 285], fill=110)
    star = [(c + (225 if i % 2 == 0 else 92) * math.sin(i * math.pi / 5), c - 40 - (225 if i % 2 == 0 else 92) * math.cos(i * math.pi / 5)) for i in range(10)]
    d.polygon(star, fill=175)
    d.polygon([(40, 600), (n - 40, 600), (n - 90, 790), (90, 790)], fill=60)
    d.polygon([(60, 612), (n - 60, 612), (n - 106, 778), (106, 778)], fill=140)
    f = fit(BLOCK, 'CHAMPION', 700)
    box = f.getbbox('CHAMPION')
    d.text((c - (box[0] + box[2]) / 2, 695 - (box[1] + box[3]) / 2), 'CHAMPION', font=f, fill=235)
    s.filter(ImageFilter.GaussianBlur(3)).save(os.path.join(OUT, 'belt.png'))


def poster():
    """The fight poster beside the ring; a player's own cover picture takes its place."""
    w, h = 1024, 1434
    im = Image.new('RGB', (w, h), (222, 206, 176))
    d = ImageDraw.Draw(im)
    red, ink = (176, 20, 26), (24, 19, 20)
    d.rectangle([0, 0, w, 860], fill=red)
    # rays from behind the ring
    for i in range(-14, 15):
        a = math.pi / 2 + i * 0.115
        d.polygon([(w / 2, 900), (w / 2 + 1500 * math.cos(a - 0.026), 900 - 1500 * math.sin(a - 0.026)),
                   (w / 2 + 1500 * math.cos(a + 0.026), 900 - 1500 * math.sin(a + 0.026))], fill=(150, 12, 20))
    # the ring, seen from its corner
    mid, near, far, left, right = w / 2, 830, 610, (60, 705), (w - 60, 705)
    d.polygon([left, (mid, far), right, (mid, near)], fill=(222, 206, 176))
    d.polygon([left, (mid, near), (mid, near + 120), (left[0], left[1] + 95)], fill=ink)
    d.polygon([right, (mid, near), (mid, near + 120), (right[0], right[1] + 95)], fill=(48, 38, 38))
    for k in (62, 124, 186):
        d.line([left[0], left[1] - k, mid, far - k * 0.8], fill=ink, width=5)
        d.line([right[0], right[1] - k, mid, far - k * 0.8], fill=ink, width=5)
        d.line([left[0], left[1] - k, mid, near - k * 1.25, right[0], right[1] - k], fill=ink, width=11)
    for x, y, t, ww in ((left[0], left[1], 210, 16), (right[0], right[1], 210, 16), (mid, far, 170, 12), (mid, near, 262, 24)):
        d.rectangle([x - ww / 2, y - t, x + ww / 2, y + 4], fill=ink)
    f = fit(BLOCK, 'TONIGHT IN THE RING', 900)
    d.text((62, 46), 'TONIGHT IN THE RING', font=f, fill=(222, 206, 176))
    f = fit(TAG, 'VENDETTA', 930)
    box = f.getbbox('VENDETTA')
    d.text((w / 2 - (box[0] + box[2]) / 2, 170), 'VENDETTA', font=f, fill=(245, 232, 206), stroke_width=12, stroke_fill=ink)
    d.rectangle([0, 1010, w, 1020], fill=ink)
    f = fit(BLOCK, 'NO EMULATOR', 900)
    box = f.getbbox('NO EMULATOR')
    d.text((62 - box[0], 1052 - box[1]), 'NO EMULATOR', font=f, fill=ink)
    y = 1052 + box[3] - box[1] + 34
    f = fit(BLOCK, 'NO HOLDS BARRED', 900)
    box = f.getbbox('NO HOLDS BARRED')
    d.text((62 - box[0], y - box[1]), 'NO HOLDS BARRED', font=f, fill=red)
    # paper: folds, wear at the edges
    paper = noise(w, h, 60).point(lambda v: 214 + v // 7)
    p = ImageDraw.Draw(paper)
    for q in (h // 3, 2 * h // 3):
        p.line([0, q, w, q + 3], fill=170, width=3)
    p.line([w // 2, 0, w // 2 + 3, h], fill=178, width=3)
    im = ImageChops.multiply(im, Image.merge('RGB', [paper.filter(ImageFilter.GaussianBlur(1.2))] * 3))
    im.save(os.path.join(OUT, 'poster.png'))


for draw in (mural, tags, mat, apron, belt, poster):
    draw()
