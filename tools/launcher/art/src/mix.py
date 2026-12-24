"""Turns arena.py's render into the launcher's pictures: takes the noise out of each group of lights and writes
arena-house.jpg, arena-ring.jpg, arena-red.jpg and arena-gold.jpg, and copies arena.txt and the poster.

    pip install numpy pillow OpenEXR pyoidn
    python3 mix.py <render folder> <output folder> <texture folder>

A value v in a JPEG stands for light of (v / 255) ^ 2.2 * 4 (arena.frag turns it back), so bright lamps keep some detail.
"""
import os, shutil, sys
import numpy as np
import OpenEXR
import pyoidn
from PIL import Image

src, out, tex = sys.argv[1:4]
parts = {}
for p in OpenEXR.File(os.path.join(src, 'arena.exr')).parts:
    ch = p.channels
    if len(ch) == 1:
        px = next(iter(ch.values())).pixels
        px = px[..., :3] if px.ndim == 3 else px
    else:
        px = np.stack([ch[k].pixels for k in sorted(ch)], -1)
    parts[p.name().split('.', 1)[-1]] = np.ascontiguousarray(px, np.float32)
albedo, normal = np.clip(parts['Denoising Albedo'], 0, 1), parts['Denoising Normal']


def denoise(colour):
    h, w, _ = colour.shape
    result = np.zeros_like(colour)
    with pyoidn.Device() as dev:
        dev.commit()
        with pyoidn.Filter(dev, pyoidn.OIDN_FILTER_TYPE_RT) as f:
            for name, a in ((pyoidn.OIDN_IMAGE_COLOR, colour), (pyoidn.OIDN_IMAGE_ALBEDO, albedo), (pyoidn.OIDN_IMAGE_NORMAL, normal),
                            (pyoidn.OIDN_IMAGE_OUTPUT, result)):
                f.set_image(name, a, pyoidn.OIDN_FORMAT_FLOAT3, w, h)
            f.set_bool('hdr', True)
            f.commit()
            f.execute()
    return result


for group in ('house', 'ring', 'red', 'gold'):
    c = np.clip(denoise(parts['Combined_' + group]), 0, 4) / 4
    c = (c ** (1 / 2.2) * 255 + 0.5).astype(np.uint8)
    path = os.path.join(out, f'arena-{group}.jpg')
    Image.fromarray(c).save(path, quality=90, subsampling=0, optimize=True)
    print(path, os.path.getsize(path))
shutil.copy(os.path.join(src, 'arena.txt'), out)
Image.open(os.path.join(tex, 'poster.png')).convert('RGB').save(os.path.join(out, 'poster.jpg'), quality=90)
