"""Generate Plume's app icon (feather on a violet->cyan rounded square)."""
import math, sys
from PIL import Image, ImageDraw, ImageFilter

S = 1024

def lerp(a, b, t):
    return tuple(int(a[i] + (b[i] - a[i]) * t) for i in range(len(a)))

def make(size_px=S):
    # background gradient (diagonal)
    bg = Image.new("RGBA", (S, S))
    c1, c2 = (124, 92, 255), (34, 211, 238)
    px = bg.load()
    for y in range(S):
        for x in range(S):
            t = (x * 0.55 + (S - y) * 0.45) / S
            t = max(0, min(1, t))
            px[x, y] = lerp(c1, c2, t) + (255,)
    mask = Image.new("L", (S, S), 0)
    ImageDraw.Draw(mask).rounded_rectangle([40, 40, S - 40, S - 40], radius=230, fill=255)
    out = Image.new("RGBA", (S, S), (0, 0, 0, 0))
    out.paste(bg, (0, 0), mask)

    # subtle top sheen
    sheen = Image.new("RGBA", (S, S), (0, 0, 0, 0))
    ImageDraw.Draw(sheen).ellipse([-200, -620, S + 200, 430], fill=(255, 255, 255, 38))
    sheen_masked = Image.new("RGBA", (S, S), (0, 0, 0, 0))
    sheen_masked.paste(sheen, (0, 0), mask)
    out = Image.alpha_composite(out, sheen_masked)

    # feather: spine is a gentle curve from bottom-left to top-right
    def spine(t):
        # quadratic bezier
        p0, p1, p2 = (255, 790), (560, 600), (770, 225)
        x = (1 - t) ** 2 * p0[0] + 2 * (1 - t) * t * p1[0] + t * t * p2[0]
        y = (1 - t) ** 2 * p0[1] + 2 * (1 - t) * t * p1[1] + t * t * p2[1]
        dx = 2 * (1 - t) * (p1[0] - p0[0]) + 2 * t * (p2[0] - p1[0])
        dy = 2 * (1 - t) * (p1[1] - p0[1]) + 2 * t * (p2[1] - p1[1])
        l = math.hypot(dx, dy)
        return (x, y), (dx / l, dy / l)

    left, right = [], []
    N = 120
    for i in range(N + 1):
        t = 0.16 + 0.84 * i / N
        (x, y), (tx, ty) = spine(t)
        nx, ny = -ty, tx
        u = (t - 0.16) / 0.84
        w = 150 * (math.sin(math.pi * min(1, u)) ** 0.6) * (1 - 0.35 * u) * (0.55 + 0.45*min(1,u*3))
        wl = w * 0.78
        wr = w * 1.12
        left.append((x + nx * wl, y + ny * wl))
        right.append((x - nx * wr, y - ny * wr))
    poly = left + right[::-1]

    fl = Image.new("RGBA", (S, S), (0, 0, 0, 0))
    d = ImageDraw.Draw(fl)
    d.polygon(poly, fill=(255, 255, 255, 255))

    # barb notches: thin wedges cut out of the vane
    cut = Image.new("L", (S, S), 0)
    dc = ImageDraw.Draw(cut)
    for t, side, depth in [(0.40, -1, 0.62), (0.58, -1, 0.55), (0.48, 1, 0.6), (0.70, 1, 0.5)]:
        (x, y), (tx, ty) = spine(t)
        nx, ny = -ty, tx
        u = (t - 0.16) / 0.84
        w = 150 * (math.sin(math.pi * min(1, u)) ** 0.6) * (1 - 0.35 * u) * (0.55 + 0.45*min(1,u*3))
        w *= 0.78 if side > 0 else 1.12
        edge = (x + side * nx * (w + 30) + tx * 30, y + side * ny * (w + 30) + ty * 30)
        inner = (x + side * nx * w * (1 - depth) - tx * 40, y + side * ny * w * (1 - depth) - ty * 40)
        edge2 = (edge[0] - tx * 26, edge[1] - ty * 26)
        dc.polygon([edge, inner, edge2], fill=255)
    fl_a = fl.split()[3]
    fl_a = Image.composite(Image.new("L", (S, S), 0), fl_a, cut)
    fl.putalpha(fl_a)

    # spine (quill), slightly tinted so it reads on white
    d2 = ImageDraw.Draw(fl)
    pts = [spine(0.05 + 0.83 * i / 60)[0] for i in range(61)]
    d2.line(pts, fill=(124, 92, 255, 255), width=16, joint="curve")
    # quill end continues past vane in white
    q = [spine(-0.10 + 0.27 * i / 20)[0] for i in range(21)]
    d2.line(q, fill=(255, 255, 255, 255), width=26, joint="curve")

    # drop shadow
    shadow = Image.new("RGBA", (S, S), (0, 0, 0, 0))
    shadow.putalpha(fl.split()[3].filter(ImageFilter.GaussianBlur(18)).point(lambda a: a * 0.35))
    shadow = shadow.transform((S, S), Image.AFFINE, (1, 0, -10, 0, 1, -18))
    out = Image.alpha_composite(out, shadow)
    out = Image.alpha_composite(out, fl)
    return out

if __name__ == "__main__":
    dst = sys.argv[1]
    img = make()
    img.save(dst + ".png")
    sizes = [(16, 16), (20, 20), (24, 24), (32, 32), (40, 40), (48, 48), (64, 64), (128, 128), (256, 256)]
    img.save(dst, format="ICO", sizes=sizes)
    img.resize((256, 256), Image.LANCZOS).save(dst.replace(".ico", "_256.png"))
