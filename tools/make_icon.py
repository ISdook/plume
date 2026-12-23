"""Plume's app icon: the user's glossy steel-blue feather (res/icon-source.png, "The Precision Feather"), cut out
of its card, cleaned, and centred by its visual weight on a dark rounded tile. The small sizes (16-24 px) get the
feather a little bigger, brighter and crisper so it doesn't go dim in the taskbar and tray.

python3 tools/make_icon.py res
writes res/plume.ico (16-256), res/plume_256.png, res/plume_mark.png (feather alone, for the sidebar),
res/wizard.bmp and res/header.bmp (installer pictures)."""
import math, os, sys
from PIL import Image, ImageChops, ImageDraw, ImageEnhance, ImageFilter, ImageFont

S = 1024
HERE = os.path.dirname(os.path.abspath(__file__))


def lerp(a, b, t):
    return tuple(int(round(a[i] + (b[i] - a[i]) * t)) for i in range(len(a)))


def feather():
    """The feather alone, RGBA, cut out of the card: alpha from the distance to the card's colour, the colour
    un-mixed from it, stray specks removed, then enlarged smoothly with crisp edges."""
    src = Image.open(os.path.join(HERE, "..", "res", "icon-source.png")).convert("RGB")
    crop = src.crop((80, 45, 262, 203))  # the feather (not the card's title, caption or corner badge)
    bg = (27, 31, 38)
    w, h = crop.size
    out = Image.new("RGBA", crop.size)
    pi, po = crop.load(), out.load()
    for y in range(h):
        for x in range(w):
            c = pi[x, y]
            a = max(0.0, min(1.0, (max(abs(c[i] - bg[i]) for i in range(3)) - 10) / 50))
            po[x, y] = tuple(max(0, min(255, int((c[i] - bg[i] * (1 - a)) / a))) for i in range(3)) + (int(a * 255),) if a > 0 else (0, 0, 0, 0)
    out.putalpha(out.split()[3].filter(ImageFilter.MedianFilter(3)))
    big = out.resize((w * 6, h * 6), Image.LANCZOS).filter(ImageFilter.GaussianBlur(3))
    big.putalpha(big.split()[3].point(lambda v: 0 if v < 40 else min(255, int((v - 40) * 1.25))))
    big = big.filter(ImageFilter.UnsharpMask(radius=3, percent=60, threshold=2))
    return big.crop(big.getbbox())


def weight_centre(img):
    """Where the feather's visual weight sits: the alpha-weighted centroid, blended a little with the middle of
    its bounds, half and half (a pure centroid pulls a diagonal feather too far toward its vane)."""
    a = img.split()[3]
    w, h = a.size
    px = a.load()
    sx = sy = sw = 0.0
    for y in range(0, h, 2):
        for x in range(0, w, 2):
            v = px[x, y]
            sx += x * v
            sy += y * v
            sw += v
    cx, cy = sx / sw, sy / sw
    return 0.5 * cx + 0.5 * w / 2, 0.5 * cy + 0.5 * h / 2


def tile():
    out = Image.new("RGBA", (S, S), (0, 0, 0, 0))
    m, r = 40, 230
    mask = Image.new("L", (S, S), 0)
    ImageDraw.Draw(mask).rounded_rectangle([m, m, S - m, S - m], radius=r, fill=255)
    g = Image.new("RGBA", (1, S))
    for y in range(S):
        g.putpixel((0, y), lerp((38, 44, 58), (13, 16, 22), y / (S - 1)) + (255,))
    out.paste(g.resize((S, S)), (0, 0), mask)
    sh = Image.new("L", (S, S), 0)
    ImageDraw.Draw(sh).ellipse([-150, -700, S + 150, 420], fill=46)
    sh = ImageChops.multiply(sh.filter(ImageFilter.GaussianBlur(120)), mask)
    wl = Image.new("RGBA", (S, S), (255, 255, 255, 0))
    wl.putalpha(sh)
    out = Image.alpha_composite(out, wl)
    ImageDraw.Draw(out).rounded_rectangle([m, m, S - m, S - m], radius=r, outline=(255, 255, 255, 46), width=10)
    return out


def place(f, size_frac, bright=1.0):
    """The feather on the tile at `size_frac` of the tile, centred by its weight, with a soft shadow."""
    if bright != 1.0:
        rgb = ImageEnhance.Brightness(f.convert("RGB")).enhance(bright)
        rgb = ImageEnhance.Contrast(rgb).enhance(1.08)
        f = Image.merge("RGBA", (*rgb.split(), f.split()[3]))
    sc = S * size_frac / max(f.size)
    fs = f.resize((int(f.size[0] * sc), int(f.size[1] * sc)), Image.LANCZOS)
    cx, cy = weight_centre(fs)
    ox, oy = int(round(S / 2 - cx)), int(round(S / 2 - cy))
    lay = Image.new("RGBA", (S, S), (0, 0, 0, 0))
    lay.paste(fs, (ox, oy), fs)
    shadow = Image.new("RGBA", (S, S), (0, 0, 0, 0))
    shadow.putalpha(lay.split()[3].filter(ImageFilter.GaussianBlur(26)).point(lambda v: int(v * 0.5)))
    shadow = shadow.transform((S, S), Image.AFFINE, (1, 0, 0, 0, 1, -22))
    return Image.alpha_composite(Image.alpha_composite(tile(), shadow), lay)


def small(img, n):
    cur = img
    while cur.size[0] > n * 4:
        cur = cur.resize((cur.size[0] // 2, cur.size[1] // 2), Image.LANCZOS)
    cur = cur.resize((n, n), Image.LANCZOS)
    if n <= 48:
        cur = cur.filter(ImageFilter.UnsharpMask(radius=0.6, percent=90 if n <= 24 else 60, threshold=0))
    return cur


if __name__ == "__main__":
    dst = sys.argv[1] if len(sys.argv) > 1 else "res"
    f = feather()
    big = place(f, 0.80)
    tiny = place(f, 0.90, bright=1.35)  # 16-24 px: bigger, brighter, crisper
    sizes = [16, 20, 24, 32, 40, 48, 64, 128, 256]
    frames = [small(tiny if n <= 24 else big, n) for n in sizes]
    frames[-1].save(os.path.join(dst, "plume.ico"), format="ICO", sizes=[(n, n) for n in sizes], append_images=frames[:-1])
    frames[-1].save(os.path.join(dst, "plume_256.png"))
    # the sidebar's mark: the feather alone, slightly brighter, centred by its weight in a square
    rgb = ImageEnhance.Brightness(f.convert("RGB")).enhance(1.15)
    fb = Image.merge("RGBA", (*rgb.split(), f.split()[3]))
    side = int(max(fb.size) * 1.04)
    cx, cy = weight_centre(fb)
    sq = Image.new("RGBA", (side, side), (0, 0, 0, 0))
    sq.paste(fb, (int(side / 2 - cx), int(side / 2 - cy)), fb)
    small(sq, 256).save(os.path.join(dst, "plume_mark.png"))
    # installer pictures: the icon and the name on Plume's dark canvas
    wiz = Image.new("RGB", (164, 314), (11, 12, 17))
    wd = ImageDraw.Draw(wiz)
    for y in range(314):
        wd.line([(0, y), (164, y)], fill=lerp((22, 26, 36), (10, 11, 15), y / 313))
    ti = small(big, 96)
    wiz.paste(ti, (34, 70), ti)
    try:
        fbd, frg = ImageFont.truetype("DejaVuSans-Bold.ttf", 26), ImageFont.truetype("DejaVuSans.ttf", 12)
    except OSError:
        fbd = frg = ImageFont.load_default()
    wd.text((82, 196), "Plume", fill=(235, 240, 248), font=fbd, anchor="mm")
    wd.text((82, 222), "mouse control", fill=(150, 160, 178), font=frg, anchor="mm")
    wiz.save(os.path.join(dst, "wizard.bmp"))
    hdr = Image.new("RGB", (150, 57), (255, 255, 255))
    th = small(big, 44)
    hdr.paste(th, (100, 6), th)
    hdr.save(os.path.join(dst, "header.bmp"))
