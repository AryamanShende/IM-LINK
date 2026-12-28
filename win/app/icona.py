#!/usr/bin/env python3
"""Makes logo.png (waiting screen) and icona.ico from stravex.png (needs Pillow and numpy). Run only to change them:
both files are in the repo. The wordmark's dark grey becomes white, because the app is black; the blue is untouched.
The icon is the whole logo in its own colours, as wide as a white square allows."""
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

intero = ritaglia(np.ones_like(alfa), 0x30)               # the logo's own dark grey
n = 1024
lati = [16, 20, 24, 32, 40, 48, 64, 128, 256]


def icona(lato):
    im = Image.new('RGBA', (n, n))
    bordo = 0 if lato <= 48 else 16
    ImageDraw.Draw(im).rounded_rectangle((bordo, bordo, n - 1 - bordo, n - 1 - bordo), 120, fill=(255, 255, 255, 255))
    k = (n * (0.96 if lato <= 48 else 0.88)) / intero.width
    segno = intero.resize((round(intero.width * k), round(intero.height * k)), Image.LANCZOS)
    im.alpha_composite(segno, ((n - segno.width) // 2, (n - segno.height) // 2))
    return im.resize((lato, lato), Image.LANCZOS)


im = [icona(x) for x in lati]
im[-1].save('icona.ico', sizes=[(x, x) for x in lati], append_images=im[:-1])
