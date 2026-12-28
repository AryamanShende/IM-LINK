#!/usr/bin/env python3
"""Makes logo.png (waiting screen) and icona.ico from stravex.png (needs Pillow and numpy). Run only to change them:
both files are in the repo. The wordmark's dark grey becomes white, because the app is black; the blue is untouched.
The icon is the logo's X on white: the whole wordmark cannot be read at taskbar size."""
import numpy as np
from PIL import Image, ImageDraw

BLU = np.array([0x31, 0x78, 0xd9], float)
a = np.asarray(Image.open('stravex.png').convert('RGB')).astype(float)
# white background -> transparency. The grey and the blue have the same red, so one formula serves both.
alfa = np.clip((255 - a[..., 0]) / (255 - BLU[0]), 0, 1)
# the X by position, so its soft edges stay whole: right of the E, above the line
y, x = np.indices(alfa.shape)
blu = (x >= 1255) & (y < 612) & ~((x <= 1293) & (y > 460) & (y < 600))


def ritaglia(maschera, chiaro):
    px = np.zeros(a.shape[:2] + (4,), np.uint8)
    px[..., :3] = np.where(blu[..., None], BLU, chiaro)
    px[..., 3] = np.round(alfa * maschera * 255)
    im = Image.fromarray(px)
    return im.crop(im.getchannel('A').point(lambda v: 255 * (v > 24)).getbbox())


ritaglia(np.ones_like(alfa), 255).save('logo.png', optimize=True)

ics = ritaglia(blu, 255)
n = 1024
fondo = Image.new('RGBA', (n, n))
ImageDraw.Draw(fondo).rounded_rectangle((32, 32, n - 32, n - 32), 210, fill=(255, 255, 255, 255))
lati = [16, 20, 24, 32, 40, 48, 64, 128, 256]


def icona(lato):
    k = (860 if lato <= 32 else 740) / max(ics.size)      # small sizes: a larger X
    segno = ics.resize((round(ics.width * k), round(ics.height * k)), Image.LANCZOS)
    im = fondo.copy()
    im.alpha_composite(segno, ((n - segno.width) // 2, (n - segno.height) // 2))
    return im.resize((lato, lato), Image.LANCZOS)


im = [icona(x) for x in lati]
im[-1].save('icona.ico', sizes=[(x, x) for x in lati], append_images=im[:-1])
