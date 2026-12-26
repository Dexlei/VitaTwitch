"""Convierte las listas de dibujo en PNG de 960x544. Las formas se pintan sin
suavizado, igual que la GPU de la consola: lo que se ve suave aqui, lo es alli."""
import glob, sys, functools
from PIL import Image, ImageDraw, ImageFont, ImageChops
F = ["assets/nunito-regular.ttf", "assets/nunito-bold.ttf", "C:/Windows/Fonts/segoeui.ttf"]
CJK = "C:/Windows/Fonts/malgun.ttf"
rgba = lambda c: (c & 255, c >> 8 & 255, c >> 16 & 255, c >> 24 & 255)
font = functools.lru_cache(None)(lambda p, s: ImageFont.truetype(p, s))
tex = functools.lru_cache(400)(lambda p: Image.open(p).convert("RGBA"))
def render(txt, png):
    cv = Image.new("RGBA", (960, 544), (14, 14, 16, 255)); clip = None; on = False
    for line in open(txt, encoding="utf8", errors="replace"):
        a = line.rstrip("\n").split("\t"); k = a[0]
        if k == "K": on = a[1] == "1"; continue
        if k == "Q": clip = tuple(map(int, a[1:5])); continue
        lay = Image.new("RGBA", cv.size); d = ImageDraw.Draw(lay)
        if k == "R":
            x, y, w, h = map(float, a[1:5])
            if w <= 0 or h <= 0: continue
            d.rectangle((round(x), round(y), round(x + w) - 1, round(y + h) - 1), fill=rgba(int(a[5]))) if round(w) and round(h) else None
        elif k == "C":
            x, y, r = map(float, a[1:4]); d.ellipse((x - r, y - r, x + r, y + r), fill=rgba(int(a[4])))
        elif k == "L": d.line(list(map(float, a[1:5])), fill=rgba(int(a[5])))
        elif k == "T":
            p = F[int(a[1])]; t = a[6]
            d.text((int(a[3]), int(a[4])), t, font=font(CJK if any(ord(c) > 0x2E80 for c in t) else p, float(a[2])), fill=rgba(int(a[5])), anchor="ls")
        elif k == "G":
            x, y, w, h = (round(float(v)) for v in a[1:5])
            if w <= 0 or h <= 0: continue
            g = Image.new("RGBA", (2, 2))
            for i, q in enumerate([(0, 0), (1, 0), (0, 1), (1, 1)]): g.putpixel(q, rgba(int(a[5 + i])))
            lay.paste(g.resize((w, h), Image.BILINEAR, box=(.5, .5, 1.5, 1.5)), (x, y))
        elif k == "A": # foto redonda
            x, y, r = map(float, a[2:5]); n = round(2 * r); m = Image.new("L", (n, n)); ImageDraw.Draw(m).ellipse((0, 0, n - 1, n - 1), fill=255)
            lay.paste(tex(a[1]).resize((n, n), Image.BILINEAR), (round(x - r), round(y - r)), m)
        elif k == "I":
            x, y, u, v, w, h, sx, sy = map(float, a[2:10]); im = tex(a[1])
            if a[1].endswith("video.png"): im = im.resize((1280, 720))
            dw, dh = round(w * sx), round(h * sy)
            if dw <= 0 or dh <= 0: continue
            im = im.resize((dw, dh), Image.BILINEAR, box=(u, v, min(u + w, im.width), min(v + h, im.height)), reducing_gap=None)
            c = rgba(int(a[10]))
            if c != (255, 255, 255, 255): im = ImageChops.multiply(im, Image.new("RGBA", im.size, c))
            lay.paste(im, (round(x), round(y)))
        if on and clip:
            m = Image.new("RGBA", cv.size); b = (max(0, clip[0]), max(0, clip[1]), min(960, clip[2]), min(544, clip[3])); m.paste(lay.crop(b), b[:2]); lay = m
        cv = Image.alpha_composite(cv, lay)
    cv.convert("RGB").save(png)
for d in sys.argv[1:]:
    for f in sorted(glob.glob(d + "/*.txt")): render(f, f[:-3] + "png")
