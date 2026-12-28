#!/usr/bin/env python3
"""Draws icona.ico and logo.jpg for STX Link (needs Pillow). Run only to change them: both files are in the repo.
A dot sending out two waves, black on yellow, so it stands apart from the original's black icon in the taskbar."""
from PIL import Image, ImageDraw, ImageFont

GIALLO, NERO = (0xfe, 0xd4, 0x01), (18, 18, 18)


def segno(d, cx, cy, u, spessore):
    """Dot at (cx, cy) and two quarter waves towards the top right. u = unit."""
    r = 1.25 * u
    d.ellipse((cx - r, cy - r, cx + r, cy + r), fill=NERO)
    for raggio in (3.6 * u, 6.3 * u):
        d.arc((cx - raggio, cy - raggio, cx + raggio, cy + raggio), -90, 0, fill=NERO, width=round(spessore * u))
        for x, y in ((cx, cy - raggio + spessore * u / 2), (cx + raggio - spessore * u / 2, cy)):
            q = spessore * u / 2
            d.ellipse((x - q, y - q, x + q, y + q), fill=NERO)


def icona(lato):
    n = 1024
    im = Image.new('RGBA', (n, n))
    d = ImageDraw.Draw(im)
    d.rounded_rectangle((32, 32, n - 32, n - 32), 210, fill=GIALLO + (255,))
    segno(d, 300, 724, 78, 1.45)
    return im.resize((lato, lato), Image.LANCZOS)


lati = [16, 20, 24, 32, 40, 48, 64, 128, 256]
im = [icona(x) for x in lati]
im[-1].save('icona.ico', sizes=[(x, x) for x in lati], append_images=im[:-1])

n = 1120                                             # logo tondo della schermata d'attesa
g = Image.new('RGB', (n, n), GIALLO)
d = ImageDraw.Draw(g)
segno(d, 420, 560, 52, 1.45)
f = ImageFont.truetype('seguibl.ttf', 210)
d.text((n / 2, 800), 'STX', font=f, fill=NERO, anchor='mm')
g.resize((560, 560), Image.LANCZOS).save('logo.jpg', quality=93)
