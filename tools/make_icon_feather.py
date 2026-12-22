"""Plume's app icon, "The Precision Feather": a glossy steel-blue geometric feather (faceted barbs on a curved
quill) on a dark rounded tile. Drawn as vectors at 2048 px and scaled down, so every size is crisp.

python3 tools/make_icon_feather.py res
writes res/plume.ico (16-256), res/plume_256.png (tile), res/plume_mark.png (feather alone, transparent,
used by the app's sidebar), res/wizard.bmp and res/header.bmp (installer pictures)."""
import math, os, sys
from PIL import Image, ImageDraw, ImageFilter, ImageFont

S = 2048  # working size


def bez(t, p0=(430, 1720), p1=(1080, 1330), p2=(1660, 420)):
    x = (1 - t) ** 2 * p0[0] + 2 * (1 - t) * t * p1[0] + t * t * p2[0]
    y = (1 - t) ** 2 * p0[1] + 2 * (1 - t) * t * p1[1] + t * t * p2[1]
    dx = 2 * (1 - t) * (p1[0] - p0[0]) + 2 * t * (p2[0] - p1[0])
    dy = 2 * (1 - t) * (p1[1] - p0[1]) + 2 * t * (p2[1] - p1[1])
    l = math.hypot(dx, dy)
    return (x, y), (dx / l, dy / l)


def off(p, v, k):
    return (p[0] + v[0] * k, p[1] + v[1] * k)


def lerp(a, b, t):
    return tuple(int(round(a[i] + (b[i] - a[i]) * t)) for i in range(len(a)))


LIGHT, MID, DARK = (176, 208, 238), (94, 138, 186), (44, 72, 110)


def feather():
    """The feather alone on transparent, S x S."""
    img = Image.new("RGBA", (S, S), (0, 0, 0, 0))
    d = ImageDraw.Draw(img)
    # barbs: faceted blades along the quill; (t0, t1, side, length, sweep) side +1 = upper-left, -1 = lower-right
    up = [(0.28, 0.46, 1, 380, 0.55), (0.40, 0.60, 1, 500, 0.6), (0.54, 0.74, 1, 540, 0.68),
          (0.68, 0.88, 1, 500, 0.8), (0.82, 1.03, 1, 360, 1.25)]
    dn = [(0.26, 0.42, -1, 330, 0.75), (0.36, 0.54, -1, 450, 0.75), (0.48, 0.68, -1, 520, 0.72),
          (0.62, 0.82, -1, 500, 0.75), (0.76, 0.97, -1, 380, 0.95)]
    blades = []
    for (t0, t1, side, length, sweep) in up + dn:
        (a, ta), (b, tb) = bez(t0), bez(t1)
        n = (-ta[1] * side, ta[0] * side)  # outward normal at the blade's root
        # the tip leans forward along the quill (sweep) and out (normal)
        dirx, diry = n[0] + ta[0] * sweep, n[1] + ta[1] * sweep
        dl = math.hypot(dirx, diry)
        tip = (b[0] + dirx / dl * length, b[1] + diry / dl * length)
        back = (a[0] + dirx / dl * length * 0.8, a[1] + diry / dl * length * 0.8)
        blades.append((a, b, tip, back, side, t0))
    # a soft shadow under the whole feather
    sh = Image.new("L", (S, S), 0)
    ds = ImageDraw.Draw(sh)
    for a, b, tip, back, side, t0 in blades:
        ds.polygon([a, b, tip, back], fill=255)
    q = [bez(-0.02 + 1.02 * i / 80)[0] for i in range(81)]
    ds.line(q, fill=255, width=40)
    shadow = Image.new("RGBA", (S, S), (0, 0, 0, 0))
    shadow.putalpha(sh.filter(ImageFilter.GaussianBlur(36)).point(lambda v: int(v * 0.55)))
    shadow = shadow.transform((S, S), Image.AFFINE, (1, 0, -14, 0, 1, -34))
    img = Image.alpha_composite(img, shadow)
    d = ImageDraw.Draw(img)
    # blades, back to front: two facets each (a light face and a darker face split along the blade's middle)
    for a, b, tip, back, side, t0 in sorted(blades, key=lambda x: x[5]):
        mid = ((a[0] + b[0]) / 2, (a[1] + b[1]) / 2)
        g = 0.25 + 0.75 * t0  # later blades (top right) catch more light
        face1 = lerp(MID, LIGHT, g * (0.85 if side > 0 else 0.6))
        face2 = lerp(DARK, MID, g * (0.9 if side > 0 else 0.7))
        d.polygon([a, mid, tip, back], fill=face1 + (232,))
        d.polygon([mid, b, tip], fill=face2 + (232,))
        # crisp lit rim on the blade's outer edges
        rim = lerp(LIGHT, (255, 255, 255), 0.4) + (210,)
        d.line([back, tip, b], fill=rim, width=7, joint="curve")
        d.line([a, back], fill=lerp(LIGHT, MID, 0.4) + (150,), width=5)
    # the quill: a bright tapered stroke with a highlight line
    pts = [bez(-0.04 + 1.0 * i / 120) for i in range(121)]
    for i in range(len(pts) - 1):
        (p, _), (p2, _) = pts[i], pts[i + 1]
        u = i / 120
        w = 46 * (1 - 0.7 * u) + 10
        col = lerp((150, 186, 222), (220, 234, 248), u)
        d.line([p, p2], fill=col + (255,), width=int(w))
    hl = [off(p, (-t[1], t[0]), -7) for (p, t) in pts[10:110]]
    d.line(hl, fill=(255, 255, 255, 170), width=6)
    # gloss: a soft light from the top right over everything drawn
    gl = Image.new("L", (S, S), 0)
    ImageDraw.Draw(gl).ellipse([900, -300, 2300, 1000], fill=70)
    gl = gl.filter(ImageFilter.GaussianBlur(160))
    white = Image.new("RGBA", (S, S), (255, 255, 255, 0))
    white.putalpha(Image.composite(gl, Image.new("L", (S, S), 0), img.split()[3].point(lambda v: 255 if v > 200 else 0)))
    img = Image.alpha_composite(img, white)
    return img


def tile(f):
    """The feather on the dark rounded tile."""
    out = Image.new("RGBA", (S, S), (0, 0, 0, 0))
    bg = Image.new("RGBA", (S, S))
    px = bg.load()
    top, bottom = (34, 40, 54), (13, 16, 23)
    col = [lerp(top, bottom, y / (S - 1)) + (255,) for y in range(S)]
    for y in range(S):
        for x in range(S):
            px[x, y] = col[y]
    m = 72
    mask = Image.new("L", (S, S), 0)
    ImageDraw.Draw(mask).rounded_rectangle([m, m, S - m, S - m], radius=440, fill=255)
    out.paste(bg, (0, 0), mask)
    d = ImageDraw.Draw(out)
    d.rounded_rectangle([m, m, S - m, S - m], radius=440, outline=(255, 255, 255, 40), width=10)
    fs = f.resize((int(S * 0.9), int(S * 0.9)), Image.LANCZOS)
    o = (S - fs.size[0]) // 2
    layer = Image.new("RGBA", (S, S), (0, 0, 0, 0))
    layer.paste(fs, (o - 10, o + 30), fs)
    return Image.alpha_composite(out, layer)


def small(img, n):
    """Scale down in steps (sharper than one big jump) and sharpen the small sizes a little."""
    cur = img
    while cur.size[0] > n * 4:
        cur = cur.resize((cur.size[0] // 2, cur.size[1] // 2), Image.LANCZOS)
    cur = cur.resize((n, n), Image.LANCZOS)
    if n <= 48:
        cur = cur.filter(ImageFilter.UnsharpMask(radius=0.6, percent=60, threshold=0))
    return cur


if __name__ == "__main__":
    dst = sys.argv[1] if len(sys.argv) > 1 else "res"
    f = feather()
    t = tile(f)
    sizes = [16, 20, 24, 32, 40, 48, 64, 128, 256]
    frames = [small(t, n) for n in sizes]
    frames[-1].save(os.path.join(dst, "plume.ico"), format="ICO", sizes=[(n, n) for n in sizes], append_images=frames[:-1])
    small(t, 256).save(os.path.join(dst, "plume_256.png"))
    # the sidebar's mark: the feather alone, trimmed to its bounds
    bb = f.getbbox()
    side = max(bb[2] - bb[0], bb[3] - bb[1])
    cx, cy = (bb[0] + bb[2]) // 2, (bb[1] + bb[3]) // 2
    sq = f.crop((cx - side // 2, cy - side // 2, cx + side // 2, cy + side // 2))
    small(sq, 256).save(os.path.join(dst, "plume_mark.png"))
    # installer pictures: the tile and the name on Plume's dark canvas
    wiz = Image.new("RGB", (164, 314), (11, 12, 17))
    wd = ImageDraw.Draw(wiz)
    for y in range(314):
        wd.line([(0, y), (164, y)], fill=lerp((22, 26, 36), (10, 11, 15), y / 313))
    ti = small(t, 96)
    wiz.paste(ti, (34, 70), ti)
    try:
        fb = ImageFont.truetype("DejaVuSans-Bold.ttf", 26)
        fr = ImageFont.truetype("DejaVuSans.ttf", 12)
    except OSError:
        fb = fr = ImageFont.load_default()
    wd.text((82, 196), "Plume", fill=(235, 240, 248), font=fb, anchor="mm")
    wd.text((82, 222), "mouse control", fill=(150, 160, 178), font=fr, anchor="mm")
    wiz.save(os.path.join(dst, "wizard.bmp"))
    hdr = Image.new("RGB", (150, 57), (255, 255, 255))
    th = small(t, 44)
    hdr.paste(th, (100, 6), th)
    hdr.save(os.path.join(dst, "header.bmp"))
