"""Anchos de letra para medir texto igual que la consola."""
from PIL import ImageFont; import os
o = "#define NUNITO_BOLD_SIZE %d\nstatic const unsigned short ADV[3][384] = {\n" % os.path.getsize("assets/nunito-bold.ttf")
for p in ["assets/nunito-regular.ttf", "assets/nunito-bold.ttf", "C:/Windows/Fonts/segoeui.ttf"]:
    f = ImageFont.truetype(p, 2048); o += "{" + ",".join(str(round(f.getlength(chr(c)))) if c > 31 else "0" for c in range(384)) + "},\n"
o += "};\n/* ancho en pixeles a cada tamano, con el ajuste de FreeType */\nstatic const unsigned char ADVPX[2][52][384] = {\n"
for p in ["assets/nunito-regular.ttf", "assets/nunito-bold.ttf"]:
    o += "{"
    for s in range(52):
        f = ImageFont.truetype(p, max(s, 1)); o += "{" + ",".join(str(round(f.getlength(chr(c)))) if c > 31 else "0" for c in range(384)) + "},\n"
    o += "},\n"
open("build-host/advances.h", "w").write(o + "};\n")
