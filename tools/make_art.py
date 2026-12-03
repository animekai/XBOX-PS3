#!/usr/bin/env python3
"""Genera ICON0.PNG y PIC1.PNG originales (temática Sega Saturn) para el PKG."""
import math
import random
from pathlib import Path

from PIL import Image, ImageDraw, ImageFilter, ImageFont

ROOT = Path(__file__).resolve().parent.parent
PKG = ROOT / "pkg"
FONT = "/usr/share/fonts/truetype/dejavu/DejaVuSans-Bold.ttf"

PURPLE = (150, 70, 235)
CYAN = (90, 220, 255)
PINK = (255, 105, 215)


def mix(a, b, t):
    return tuple(int(a[i] + (b[i] - a[i]) * t) for i in range(3))


def vgradient(w, h, top, bottom):
    strip = Image.new("RGB", (1, h))
    px = strip.load()
    for y in range(h):
        px[0, y] = mix(top, bottom, y / max(1, h - 1))
    return strip.resize((w, h))


def radial_glow(w, h, cx, cy, radius, color, alpha=110):
    layer = Image.new("RGBA", (w, h), (0, 0, 0, 0))
    d = ImageDraw.Draw(layer)
    steps = 28
    for i in range(steps, 0, -1):
        t = i / steps
        r = radius * t
        a = int(alpha * (1 - t) ** 1.7)
        d.ellipse((cx - r, cy - r, cx + r, cy + r), fill=color + (a,))
    return layer.filter(ImageFilter.GaussianBlur(radius * 0.18))


def stars(w, h, seed=7, count=170):
    rnd = random.Random(seed)
    layer = Image.new("RGBA", (w, h), (0, 0, 0, 0))
    d = ImageDraw.Draw(layer)
    for _ in range(count):
        x = rnd.randrange(w)
        y = rnd.randrange(int(h * 0.78))
        r = rnd.choice([1, 1, 1, 2])
        a = rnd.randrange(70, 210)
        col = rnd.choice([(255, 255, 255), CYAN, (200, 180, 255)])
        d.ellipse((x - r, y - r, x + r, y + r), fill=col + (a,))
        if r == 2 and rnd.random() < 0.25:
            d.line((x - 4, y, x + 4, y), fill=col + (a // 2,))
            d.line((x, y - 4, x, y + 4), fill=col + (a // 2,))
    return layer


def grid(w, h):
    layer = Image.new("RGBA", (w, h), (0, 0, 0, 0))
    d = ImageDraw.Draw(layer)
    horizon = int(h * 0.61)
    vpx = w // 2
    for i in range(-10, 11):
        x = vpx + i * (w // 9)
        d.line((x, h, vpx + (x - vpx) * 0.04, horizon),
               fill=PURPLE + (95,), width=max(1, w // 640))
    for i in range(1, 13):
        t = (i / 12) ** 2.1
        y = int(horizon + (h - horizon) * t)
        a = int(35 + 90 * t)
        d.line((0, y, w, y), fill=CYAN + (a,), width=max(1, w // 640))
    return layer


def ring_layer(w, h, cx, cy, r, color, width, front, angle=-20):
    layer = Image.new("RGBA", (w, h), (0, 0, 0, 0))
    d = ImageDraw.Draw(layer)
    box = (cx - r * 1.85, cy - r * 0.52, cx + r * 1.85, cy + r * 0.52)
    for k, col in enumerate((color, mix(color, (255, 255, 255), 0.45))):
        off = k * max(2, width)
        d.ellipse((box[0], box[1] + off, box[2], box[3] + off),
                  outline=col + (190,), width=max(2, width - k))
    mask = Image.new("L", (w, h), 0)
    md = ImageDraw.Draw(mask)
    if front:
        md.rectangle((0, cy, w, h), fill=255)
    else:
        md.rectangle((0, 0, w, cy), fill=255)
    mask = mask.filter(ImageFilter.GaussianBlur(max(2, r * 0.03)))
    layer.putalpha(Image.composite(layer.getchannel("A"), Image.new("L", (w, h), 0), mask))
    return layer.rotate(angle, resample=Image.BICUBIC, center=(cx, cy))


def planet(w, h, cx, cy, r):
    layer = Image.new("RGBA", (w, h), (0, 0, 0, 0))
    grad = vgradient(1, int(r * 2), (240, 205, 255), (95, 35, 165)).resize((int(r * 2), int(r * 2)))
    mask = Image.new("L", (int(r * 2), int(r * 2)), 0)
    ImageDraw.Draw(mask).ellipse((0, 0, int(r * 2) - 1, int(r * 2) - 1), fill=255)
    layer.paste(grad, (int(cx - r), int(cy - r)), mask)
    d = ImageDraw.Draw(layer)
    d.ellipse((cx - r, cy - r, cx + r, cy + r), outline=(255, 220, 255, 190), width=max(2, r // 28))
    shade = Image.new("RGBA", (w, h), (0, 0, 0, 0))
    sd = ImageDraw.Draw(shade)
    sd.ellipse((cx - r * 1.1, cy - r * 1.05, cx + r * 0.45, cy + r * 1.1), fill=(18, 4, 40, 115))
    sd.ellipse((cx - r, cy - r, cx + r, cy + r), outline=(0, 0, 0, 0))
    smask = Image.new("L", (int(r * 2), int(r * 2)), 0)
    ImageDraw.Draw(smask).ellipse((0, 0, int(r * 2) - 1, int(r * 2) - 1), fill=255)
    shade = shade.crop((int(cx - r), int(cy - r), int(cx + r), int(cy + r)))
    shade.putalpha(Image.composite(shade.getchannel("A"), Image.new("L", shade.size, 0), smask))
    layer.alpha_composite(shade, (int(cx - r), int(cy - r)))
    return layer


def console(w, h, box, small=False):
    x0, y0, x1, y1 = box
    layer = Image.new("RGBA", (w, h), (0, 0, 0, 0))
    d = ImageDraw.Draw(layer)
    d.rounded_rectangle(box, radius=max(6, (y1 - y0) // 7), fill=(18, 18, 26, 255),
                        outline=(85, 85, 105, 255), width=max(2, w // 500))
    inset = (x0 + (x1 - x0) * 0.05, y0 + (y1 - y0) * 0.08,
             x1 - (x1 - x0) * 0.05, y1 - (y1 - y0) * 0.10)
    lid = vgradient(max(2, int(inset[2] - inset[0])), max(2, int(inset[3] - inset[1])),
                    (105, 45, 180), (45, 15, 90))
    mask = Image.new("L", lid.size, 0)
    ImageDraw.Draw(mask).rounded_rectangle((0, 0, lid.width - 1, lid.height - 1),
                                           radius=max(4, lid.height // 8), fill=255)
    layer.paste(lid, (int(inset[0]), int(inset[1])), mask)
    d = ImageDraw.Draw(layer)
    d.rounded_rectangle(tuple(int(v) for v in inset), radius=max(4, int(y1 - y0) // 9),
                        outline=(190, 140, 255, 220), width=max(1, w // 800))
    d.line((x0 + 8, y0 + 3, x1 - 8, y0 + 3), fill=(210, 200, 255, 170), width=max(1, w // 700))
    pw = x1 - x0
    for i, col in enumerate(((120, 200, 255), (255, 110, 190))):
        cx = x1 - pw * (0.17 + i * 0.09)
        cy = y1 - (y1 - y0) * 0.16
        rr = max(2, pw * 0.018)
        d.ellipse((cx - rr, cy - rr, cx + rr, cy + rr), fill=col + (255,))
    fs = max(9, int((y1 - y0) * (0.13 if small else 0.15)))
    font = ImageFont.truetype(FONT, fs)
    d.text((x0 + pw * 0.10, y0 + (y1 - y0) * 0.32), "SATURN",
           font=font, fill=(235, 230, 250, 245))
    return layer


def controller(w, h, cx, cy, scale):
    bw, bh = int(150 * scale), int(74 * scale)
    x0, y0 = int(cx - bw / 2), int(cy - bh / 2)
    layer = Image.new("RGBA", (w, h), (0, 0, 0, 0))
    d = ImageDraw.Draw(layer)
    d.rounded_rectangle((x0, y0, x0 + bw, y0 + bh), radius=int(bh * 0.28),
                        fill=(24, 24, 34, 255), outline=(105, 105, 135, 255), width=max(1, int(2 * scale)))
    d.arc((x0 + bw * 0.5 - bw * 0.22, y0 - bh * 0.45, x0 + bw * 0.5 + bw * 0.22, y0 + bh * 0.3),
          180, 360, fill=CYAN + (170,), width=max(1, int(2 * scale)))
    dpadx, dpady = x0 + bw * 0.24, y0 + bh * 0.52
    s = max(2, int(7 * scale))
    d.rectangle((dpadx - s * 2.4, dpady - s * 0.7, dpadx + s * 2.4, dpady + s * 0.7), fill=(55, 55, 75))
    d.rectangle((dpadx - s * 0.7, dpady - s * 2.4, dpadx + s * 0.7, dpady + s * 2.4), fill=(55, 55, 75))
    for row in range(2):
        for col in range(3):
            bx = x0 + bw * (0.56 + col * 0.12)
            by = y0 + bh * (0.34 + row * 0.32)
            rr = max(2, int(5 * scale))
            colr = CYAN if row == 0 else PINK
            d.ellipse((bx - rr, by - rr, bx + rr, by + rr), fill=colr + (255,),
                      outline=(255, 255, 255, 170), width=1)
    return layer


def draw_title(im, icon):
    d = ImageDraw.Draw(im)
    w, h = im.size
    if icon:
        title = "SATURN"
        fs = int(h * 0.22)
        x, y = int(w * 0.05), int(h * 0.09)
        sub, sfs = "PS3 PORT v0.1", max(9, int(h * 0.075))
        sy = y + fs + int(h * 0.01)
    else:
        title = "YABA SATURN"
        fs = int(h * 0.105)
        x, y = int(w * 0.055), int(h * 0.085)
        sub, sfs = "PS3 PORT  v0.1  -  BEETLE SATURN CORE", max(12, int(h * 0.030))
        sy = y + fs + int(h * 0.022)
    font = ImageFont.truetype(FONT, fs)
    sfont = ImageFont.truetype(FONT, sfs)
    d.text((x + max(2, fs // 18), y + max(2, fs // 18)), title, font=font, fill=(8, 4, 24, 220))
    d.text((x, y), title, font=font, fill=(245, 240, 255, 255))
    d.text((x + 2, sy + 2), sub, font=sfont, fill=(8, 4, 24, 200))
    d.text((x, sy), sub, font=sfont, fill=CYAN + (255,))
    d.line((x, sy + sfs + int(h * 0.018), x + w * (0.30 if icon else 0.36), sy + sfs + int(h * 0.018)),
           fill=PINK + (230,), width=max(2, h // 150))


def render(w, h, icon=False):
    S = 3
    W, H = w * S, h * S
    im = vgradient(W, H, (5, 8, 24), (22, 10, 48)).convert("RGBA")
    cx, cy = (int(W * 0.76), int(H * 0.38)) if not icon else (int(W * 0.78), int(H * 0.40))
    r = int(H * (0.19 if not icon else 0.24))
    im = Image.alpha_composite(im, radial_glow(W, H, cx, cy, r * 2.6, PURPLE, 105))
    im = Image.alpha_composite(im, radial_glow(W, H, cx, cy, r * 1.3, PINK, 65))
    im = Image.alpha_composite(im, stars(W, H, count=260 if not icon else 90))
    im = Image.alpha_composite(im, grid(W, H))
    rr = max(3, r // 22)
    im = Image.alpha_composite(im, ring_layer(W, H, cx, cy, r, PINK, rr, False))
    im = Image.alpha_composite(im, planet(W, H, cx, cy, r))
    im = Image.alpha_composite(im, ring_layer(W, H, cx, cy, r, CYAN, rr, True))
    if icon:
        im = Image.alpha_composite(im, console(W, H, (int(W * 0.04), int(H * 0.48),
                                                       int(W * 0.60), int(H * 0.88)), small=True))
        im = Image.alpha_composite(im, controller(W, H, int(W * 0.72), int(H * 0.78), S * 0.52))
    else:
        im = Image.alpha_composite(im, console(W, H, (int(W * 0.05), int(H * 0.56),
                                                       int(W * 0.52), int(H * 0.92))))
        im = Image.alpha_composite(im, controller(W, H, int(W * 0.76), int(H * 0.83), S * 0.85))
    draw_title(im, icon)
    return im.convert("RGB").resize((w, h), Image.LANCZOS)


if __name__ == "__main__":
    icon = render(320, 176, icon=True)
    pic = render(1024, 576, icon=False)
    icon.save(PKG / "ICON0.PNG", optimize=True)
    pic.save(PKG / "PIC1.PNG", optimize=True)
    print(f"ICON0: {icon.size}  PIC1: {pic.size}")
