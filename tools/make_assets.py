"""Crea assets/ui.png (iconos y esquinas suavizadas), src/atlas.h, el icono y el LiveArea.
Uso, desde la carpeta del proyecto: python tools/make_assets.py"""
import math
from PIL import Image, ImageDraw, ImageFont
S = 8                                     # se dibuja a 8x y se reduce: bordes suaves
B, R = "assets/nunito-bold.ttf", "assets/nunito-regular.ttf"
INK = (14, 14, 16)

# ---------- iconos de 28 px ----------
N = 28
def icon(f, n=N):
    im = Image.new("L", (n * S, n * S)); f(ImageDraw.Draw(im)); return im.resize((n, n), Image.LANCZOS)
def line(d, pts, w=2.6, fill=255, close=False):
    p = [(x * S, y * S) for x, y in pts]
    if close: p += p[:2]
    d.line(p, fill=fill, width=round(w * S), joint="curve")
    for x, y in p: r = w * S / 2; d.ellipse((x - r, y - r, x + r, y + r), fill=fill)
def ring(d, x, y, r, w=2.6): d.ellipse([(v) * S for v in (x - r, y - r, x + r, y + r)], outline=255, width=round(w * S))
def disc(d, x, y, r, fill=255): d.ellipse([v * S for v in (x - r, y - r, x + r, y + r)], fill=fill)
def box(d, x, y, w, h, r, fill=None, t=2.6): d.rounded_rectangle([v * S for v in (x, y, x + w, y + h)], r * S, fill=fill, outline=255, width=round(t * S))
def compass(d): ring(d, 14, 14, 11); d.polygon([(v[0] * S, v[1] * S) for v in ((19.5, 8.5), (16, 16), (8.5, 19.5), (12, 12))], fill=255); disc(d, 14, 14, 1.5, 0)
def heart_pts(k=1.0): return [(14 + k * 0.66 * 16 * math.sin(t) ** 3, 13.4 - k * 0.66 * (13 * math.cos(t) - 5 * math.cos(2 * t) - 2 * math.cos(3 * t) - math.cos(4 * t))) for t in [i * math.pi / 60 for i in range(120)]]
def heart(d): line(d, heart_pts(.98), close=True)
def grid(d):
    for x in (3.5, 15.5):
        for y in (3.5, 15.5): box(d, x, y, 9, 9, 2.4)
def search(d): ring(d, 12, 12, 8.2, 2.9); line(d, [(18.4, 18.4), (24, 24)], 3.2)
def user(d): ring(d, 14, 9.6, 5.2); d.arc([v * S for v in (4.5, 16.5, 23.5, 35.5)], 180, 360, fill=255, width=round(2.6 * S)); line(d, [(5.8, 25), (22.2, 25)])
def refresh(d):
    d.arc([v * S for v in (4, 4, 24, 24)], -10, 285, fill=255, width=round(2.8 * S)); d.polygon([(v[0] * S, v[1] * S) for v in ((14.5, .8), (22, 5.8), (14.5, 10.6))], fill=255)
def globe(d): ring(d, 14, 14, 11, 2.3); d.ellipse([v * S for v in (9, 3, 19, 25)], outline=255, width=round(2.1 * S)); line(d, [(3.8, 14), (24.2, 14)], 2.1)
def down(d): line(d, [(7, 11), (14, 18), (21, 11)], 3)
def back(d): line(d, [(17.5, 5.5), (9, 14), (17.5, 22.5)], 3.2)
def chat(d):
    box(d, 3, 4, 22, 16, 4.5); d.polygon([(v[0] * S, v[1] * S) for v in ((7, 19), (7, 26), (14, 19))], fill=255)
    for x in (9, 14, 19): disc(d, x, 12, 1.5)
def close(d): line(d, [(7.5, 7.5), (20.5, 20.5)], 3); line(d, [(20.5, 7.5), (7.5, 20.5)], 3)
def check(d): line(d, [(5.5, 14.5), (11.5, 20.5), (22.5, 8)], 3.2)
def play(d): p = [(9.5, 6), (22, 14), (9.5, 22)]; d.polygon([(x * S, y * S) for x, y in p], fill=255); line(d, p, 3, close=True)
def eye(d):
    line(d, [(3 + i * 22 / 24, 14 - 7.2 * math.sin(math.pi * i / 24)) for i in range(25)], 2.4); line(d, [(3 + i * 22 / 24, 14 + 7.2 * math.sin(math.pi * i / 24)) for i in range(25)], 2.4); disc(d, 14, 14, 3.6)
def recent(d): ring(d, 14, 14, 10.8); line(d, [(14, 8), (14, 14.6), (18.4, 17)], 2.5)
def signal(d):
    disc(d, 14, 14, 3.2)
    for r in (7.2, 11.6):
        for a in (-48, 132): d.arc([v * S for v in (14 - r, 14 - r, 14 + r, 14 + r)], a, a + 96, fill=255, width=round(2.4 * S))
def exit_(d): line(d, [(15, 4.5), (5.5, 4.5), (5.5, 23.5), (15, 23.5)], 2.6); line(d, [(11.5, 14), (23.5, 14)], 2.6); line(d, [(19, 9.2), (23.8, 14), (19, 18.8)], 2.6)
def at(d): ring(d, 14, 14, 4.4, 2.4); d.arc([v * S for v in (3.4, 3.4, 24.6, 24.6)], 40, 360, fill=255, width=round(2.4 * S)); line(d, [(18.4, 9.8), (18.4, 15.6), (20.6, 18), (23.2, 15.6), (23.4, 13.6)], 2.3)
def b_cross(d): ring(d, 14, 14, 12, 2); line(d, [(9.8, 9.8), (18.2, 18.2)], 2.4); line(d, [(18.2, 9.8), (9.8, 18.2)], 2.4)
def b_circle(d): ring(d, 14, 14, 12, 2); ring(d, 14, 14, 6.2, 2.4)
def b_triangle(d): ring(d, 14, 14, 12, 2); line(d, [(14, 7.8), (19.6, 17.4), (8.4, 17.4)], 2.4, close=True)
def b_square(d): ring(d, 14, 14, 12, 2); line(d, [(9.2, 9.2), (18.8, 9.2), (18.8, 18.8), (9.2, 18.8)], 2.4, close=True)
ICONS = dict(EXPLORE=compass, HEART=heart, GRID=grid, SEARCH=search, USER=user, REFRESH=refresh, GLOBE=globe, DOWN=down, BACK=back, CHAT=chat, CLOSE=close, CHECK=check,
             PLAY=play, EYE=eye, RECENT=recent, SIGNAL=signal, EXIT=exit_, AT=at, CROSS=b_cross, CIRCLE=b_circle, TRIANGLE=b_triangle, SQUARE=b_square)

# ---------- logotipo de Twitch, sobre su cuadricula de 24 x 28 ----------
def logo(h, line, face=None):
    """h: alto en pixeles; line: contorno y ojos; face: cara (None = hueca)."""
    k = 40; im = Image.new("RGBA", (24 * k, 28 * k), line[:3] + (0,)); d = ImageDraw.Draw(im)
    poly = lambda pts, c: d.polygon([(x * k, y * k) for x, y in pts], fill=c)
    poly([(5, 0), (24, 0), (24, 14), (16, 22), (12, 22), (7, 27), (7, 22), (0, 22), (0, 5)], line)
    poly([(6, 2), (22, 2), (22, 13), (18, 17), (14, 17), (10.5, 20.5), (10.5, 17), (6, 17)], face or line[:3] + (0,))
    for x in (11.5, 17): d.rectangle((x * k, 5.5 * k, (x + 2) * k - 1, 11.5 * k - 1), fill=line)
    return im.resize((round(h * 24 / 28), h), Image.LANCZOS)
WHITE, BLACK = (255, 255, 255, 255), INK + (255,)

# ---------- atlas ----------
RADII = [4, 6, 8, 10, 11, 12, 14, 16, 18, 19, 22, 24, 28, 36]
W, H = 512, 256
A = Image.new("L", (W, H)); h = ["/* Generado por tools/make_assets.py */", "#pragma once", "enum {"]
x = y = 1; pos = []
for i, (k, f) in enumerate(ICONS.items()):
    if x + N + 2 > W: x = 1; y += N + 2
    A.paste(icon(f), (x, y)); pos.append((x, y)); h.append("    IC_%s," % k); x += N + 2
h += ["    IC_COUNT", "};", "#define ICON_PX %d" % N, "static const short ATLAS_ICON[IC_COUNT][2] = {" + ", ".join("{%d, %d}" % p for p in pos) + "};"]
y += N + 2; x = 1; row = 0; cs = []
for r in RADII:                           # circulo y su negativo (tapa las esquinas de las fotos)
    if x + 4 * r + 4 > W: x = 1; y += row + 2; row = 0
    c = Image.new("L", (2 * r * S, 2 * r * S)); ImageDraw.Draw(c).ellipse((0, 0, 2 * r * S - 1, 2 * r * S - 1), fill=255); c = c.resize((2 * r, 2 * r), Image.BOX)
    A.paste(c, (x, y)); A.paste(c.point(lambda v: 255 - v), (x + 2 * r + 2, y)); cs.append((r, x, y)); x += 4 * r + 4; row = max(row, 2 * r)
assert y + row <= H, (y, row)
h += ["/* radio, x, y; el negativo esta en x + 2 * radio + 2 */", "static const short ATLAS_CIRCLE[%d][3] = {" % len(cs) + ", ".join("{%d, %d, %d}" % c for c in cs) + "};", ""]
im = Image.new("RGBA", (W, H), (255, 255, 255, 0)); im.putalpha(A); im.save("assets/ui.png", optimize=True)
l = logo(44, WHITE); im = Image.new("RGBA", (48, 48), (255, 255, 255, 0)); im.paste(l, (6, 3)); im.save("assets/logo.png")
open("src/atlas.h", "w", newline="\n").write("\n".join(h))

# ---------- icono y LiveArea (PNG de 8 bits, como exige la Vita) ----------
def save(im, path):
    im = im.convert("RGB"); im.quantize(palette=im.quantize(255, kmeans=4), dither=Image.Dither.FLOYDSTEINBERG).save(path, optimize=True)
T = (145, 70, 255)                        # morado de Twitch
def put(im, l, cx, cy): im.paste(l, (cx - l.width // 2, cy - l.height // 2), l)
im = Image.new("RGB", (512, 512), T); put(im, logo(304, BLACK, WHITE), 256, 268); save(im.resize((128, 128), Image.LANCZOS), "sce_sys/icon0.png")
im = Image.new("RGB", (1680, 1000), T); put(im, logo(1240, (128, 52, 238, 255)), 1330, 560)      # logotipo gigante de fondo
put(im, logo(300, BLACK, WHITE), 240, 240); d = ImageDraw.Draw(im)
d.text((420, 210), "Twitch", font=ImageFont.truetype(B, 190), fill="white", anchor="lm"); d.text((430, 346), "para PS Vita", font=ImageFont.truetype(R, 62), fill=(236, 224, 255), anchor="lm")
save(im.resize((840, 500), Image.LANCZOS), "sce_sys/livearea/contents/bg.png")
im = Image.new("RGB", (1120, 632), INK); d = ImageDraw.Draw(im); f = ImageFont.truetype(B, 150); l = logo(230, T + (255,), WHITE)
x = (1120 - l.width - 56 - round(d.textlength("Iniciar", font=f))) // 2
put(im, l, x + l.width // 2, 322); d.text((x + l.width + 56, 312), "Iniciar", font=f, fill="white", anchor="lm"); save(im.resize((280, 158), Image.LANCZOS), "sce_sys/livearea/contents/startup.png")
