"""lamina.py salida.png columnas a.png b.png ...: junta pantallazos en una imagen."""
import sys
from PIL import Image
o, n, fs = sys.argv[1], int(sys.argv[2]), sys.argv[3:]
r = -(-len(fs) // n); im = Image.new("RGB", (n * 960 + (n + 1) * 20, r * 544 + (r + 1) * 20), (45, 45, 52))
for i, f in enumerate(fs): im.paste(Image.open(f), (20 + i % n * 980, 20 + i // n * 564))
im.save(o)
