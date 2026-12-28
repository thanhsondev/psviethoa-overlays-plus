"""Draw the in-game menu art and embed it for the loader.

Writes assets/menu_banner.png, assets/menu_footer.png and
overlay/loader/psvh_menu_art.h. Sizes must match psvh_tv_style.hpp; the PNGs
are twice as large so they stay sharp on a 4K TV.
"""
from pathlib import Path
import random

from PIL import Image, ImageDraw, ImageFilter, ImageFont

ROOT = Path(__file__).resolve().parent.parent
WIDTH, BANNER, FOOTER, RADIUS = 640, 124, 60, 14
OUT, SS = 2, 4  # output scale, drawing scale
INK = (17, 17, 19)


def ramp(stops, t):
    for (a, ca), (b, cb) in zip(stops, stops[1:]):
        if t <= b:
            k = (t - a) / (b - a)
            return tuple(round(x + (y - x) * k) for x, y in zip(ca, cb))
    return stops[-1][1]


def vertical(w, h, stops):
    strip = Image.new("RGB", (1, h))
    for y in range(h):
        strip.putpixel((0, y), ramp(stops, y / (h - 1)))
    return strip.resize((w, h))


def rounded(im, top):
    """Round the two outer corners, leave the inner edge square."""
    w, h = im.size
    r = RADIUS * SS
    mask = Image.new("L", im.size, 0)
    box = (0, 0, w - 1, h + r) if top else (0, -r, w - 1, h - 1)
    ImageDraw.Draw(mask).rounded_rectangle(box, r, fill=255)
    im = im.convert("RGBA")
    im.putalpha(mask)
    return im


def skyline(d, base, colour, lamp, seed):
    """Saigon on the right, Ho Guom's Turtle Tower on the left."""
    rnd = random.Random(seed)

    def box(x, y, w, fill=colour):
        d.rectangle((x * SS, (base - y) * SS, (x + w) * SS, base * SS), fill=fill)

    def poly(points):
        d.polygon([(x * SS, (base - y) * SS) for x, y in points], fill=colour)

    x = -4
    while x < WIDTH:  # low, quiet blocks behind the landmarks
        w = rnd.randint(14, 34)
        h = rnd.randint(7, 20) if x < 200 or x > 440 else rnd.randint(4, 10)
        box(x, h, w)
        if lamp:
            for wx in range(x + 4, x + w - 4, 6):
                if rnd.random() < 0.28 and h > 10:
                    wy = rnd.randint(5, h - 4)
                    d.rectangle((wx * SS, (base - wy) * SS, (wx + 1.6) * SS, (base - wy + 2) * SS), fill=lamp)
        x += w + rnd.randint(0, 5)
    # Landmark 81: stepped bundle with a spire
    for dx, w, h in ((0, 34, 30), (4, 26, 44), (8, 18, 56), (12, 10, 66), (15.5, 3, 76)):
        box(548 + dx, h, w)
    # Bitexco: curved blade and helipad
    poly([(486, 0), (487, 34), (491, 50), (497, 60), (504, 50), (508, 34), (509, 0)])
    poly([(500, 41), (518, 43), (518, 40), (500, 37)])
    # Turtle Tower: three receding tiers with roofs on a small island
    d.ellipse((60 * SS, (base - 5) * SS, 152 * SS, (base + 8) * SS), fill=colour)
    box(84, 21, 44)
    poly([(80, 21), (132, 21), (126, 25), (86, 25)])
    box(91, 35, 30)
    poly([(87, 35), (125, 35), (119, 39), (93, 39)])
    box(99, 46, 14)
    poly([(95, 46), (117, 46), (110, 52), (106, 57), (102, 52)])
    if lamp:
        for lx, ly in ((92, 14), (104, 14), (116, 14), (98, 31), (110, 31)):
            d.pieslice((lx * SS, (base - ly) * SS, (lx + 5) * SS, (base - ly + 9) * SS), 180, 360, fill=lamp)
            d.rectangle((lx * SS, (base - ly + 4.5) * SS, (lx + 5) * SS, (base - ly + 9) * SS), fill=lamp)


def banner():
    w, h = WIDTH * SS, BANNER * SS
    im = vertical(w, h, [(0, (20, 20, 27)), (0.38, (49, 36, 58)), (0.68, (142, 68, 88)),
                         (0.86, (231, 133, 96)), (1, (250, 184, 118))])
    glow = Image.new("L", (w, h), 0)
    ImageDraw.Draw(glow).ellipse((210 * SS, 58 * SS, 430 * SS, 160 * SS), fill=105)
    im.paste(Image.new("RGB", (w, h), (255, 205, 150)), mask=glow.filter(ImageFilter.GaussianBlur(26 * SS)))
    base = BANNER - 12
    far = Image.new("RGBA", (w, h))
    skyline(ImageDraw.Draw(far), base, (66, 40, 62, 255), None, 5)
    far = far.transpose(Image.Transpose.FLIP_LEFT_RIGHT).filter(ImageFilter.GaussianBlur(SS))
    far.putalpha(far.getchannel("A").point(lambda a: a * 90 // 255))
    im.paste(far, mask=far)
    near = Image.new("RGBA", (w, h))
    skyline(ImageDraw.Draw(near), base, (24, 20, 31, 255), (255, 206, 140, 255), 11)
    im.paste(near, mask=near)
    d = ImageDraw.Draw(im)
    d.rectangle((0, base * SS, w, h), fill=(24, 20, 31))
    rnd = random.Random(3)
    for _ in range(70):  # broken light on the water
        x, y = rnd.uniform(150, 480), rnd.uniform(base + 1, BANNER - 1)
        d.rectangle((x * SS, y * SS, (x + rnd.uniform(5, 22)) * SS, (y + 0.7) * SS), fill=(148, 84, 86))
    mark = Image.open(ROOT / "assets/psvh_mark.png").convert("RGBA")
    mark = mark.crop(mark.getchannel("A").getbbox())
    mh = 80 * SS
    mark = mark.resize((round(mark.width * mh / mark.height), mh), Image.Resampling.LANCZOS)
    pos = ((w - mark.width) // 2, 15 * SS)
    shade = Image.new("L", (w, h), 0)
    shade.paste(mark.getchannel("A"), (pos[0], pos[1] + 2 * SS))
    shade = shade.filter(ImageFilter.GaussianBlur(5 * SS)).point(lambda a: a * 190 // 255)
    im.paste(Image.new("RGB", (w, h), (16, 14, 20)), mask=shade)
    white = Image.new("RGBA", mark.size, (252, 250, 247, 255))
    white.putalpha(mark.getchannel("A"))
    keep = Image.new("L", mark.size, 0)  # the flag keeps its own colours
    ImageDraw.Draw(keep).rectangle((mark.width * 0.735, 0, mark.width, mark.height), fill=255)
    im.paste(Image.composite(mark, white, keep), pos, mark)
    return rounded(im, True)


def footer():
    w, h = WIDTH * SS, FOOTER * SS
    im = vertical(w, h, [(0, INK), (1, (30, 23, 33))])
    city = Image.new("RGBA", (w, h))
    skyline(ImageDraw.Draw(city), FOOTER, (58, 41, 57, 255), None, 21)
    city = city.resize((w, h * 3 // 5)).crop((0, 0, w, h * 3 // 5))
    im.paste(city, (0, h - city.height), city)
    d = ImageDraw.Draw(im)
    script = ImageFont.truetype("C:/Windows/Fonts/segoesc.ttf", 21 * SS)
    d.text((w // 2, 27 * SS), "Made by thanhsondev", font=script, fill=(250, 238, 230), anchor="mm")
    return rounded(im, False)


def main():
    parts = ["/* Generated by tools/build_menu_art.py. Do not edit. */\n#pragma once\n"]
    for name, im in (("banner", banner()), ("footer", footer())):
        path = ROOT / f"assets/menu_{name}.png"
        im = im.resize((im.width * OUT // SS, im.height * OUT // SS), Image.Resampling.LANCZOS)
        im.save(path, optimize=True)
        data = path.read_bytes()
        rows = (", ".join(f"0x{b:02x}" for b in data[i:i + 20]) for i in range(0, len(data), 20))
        parts.append(f"static const unsigned char psvh_menu_{name}_png[] = {{\n    " + ",\n    ".join(rows) + "\n};")
        parts.append(f"static const unsigned int psvh_menu_{name}_png_len = {len(data)};\n")
        print(path.name, im.size, len(data))
    (ROOT / "overlay/loader/psvh_menu_art.h").write_text("\n".join(parts), encoding="utf-8", newline="\n")


if __name__ == "__main__":
    main()
