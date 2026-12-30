"""Erzeugt runtime/font.h (Schrift des F12-Menues) aus DejaVu Sans Mono; nur bei Aenderungen noetig."""
import sys
from pathlib import Path

from PIL import Image, ImageDraw, ImageFont

W, H = 14, 28
CHARS = [chr(c) for c in range(32, 127)] + list("äöüÄÖÜß·–‹›●")
font = ImageFont.truetype(sys.argv[1] if len(sys.argv) > 1 else "/usr/share/fonts/TTF/DejaVuSansMono.ttf", 23)
data = bytearray()
for ch in CHARS:
    im = Image.new("L", (W, H))
    ImageDraw.Draw(im).text((0, 0), ch, font=font, fill=255)
    px = im.tobytes()
    data += bytes((px[i] >> 4) << 4 | px[i + 1] >> 4 for i in range(0, len(px), 2))
out = ["/* Erzeugt von tools/make_font.py aus DejaVu Sans Mono (Bitstream-Vera-Lizenz, freie Schrift). 4 Bit je Pixel. */",
       f"#define FONT_W {W}", f"#define FONT_H {H}", f"#define FONT_N {len(CHARS)}",
       "static const unsigned short font_chars[FONT_N] = {" + ",".join(str(ord(c)) for c in CHARS) + "};",
       "static const unsigned char font_bits[] = {"]
out += [",".join(map(str, data[i:i + 64])) + "," for i in range(0, len(data), 64)]
(Path(__file__).parent.parent / "amidecomp/runtime/font.h").write_text("\n".join(out) + "\n};\n")
