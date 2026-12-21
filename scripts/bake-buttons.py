"""Bake the Switch prompt sheet as BGRA texels with per-button ink bounds."""
from io import BytesIO
from pathlib import Path
import sys

import cairosvg
from PIL import Image


source, output = map(Path, sys.argv[1:])
sheet = Image.open(BytesIO(cairosvg.svg2png(bytestring=source.read_bytes()))).convert("RGBA")
if sheet.size != (256, 192):
    raise ValueError("Expected a 4 x 3 sheet of 64 px tiles")

with output.open("w", encoding="ascii") as out:
    out.write("constexpr Bounds kBounds[] = {\n")
    for i in range(12):
        x, y = i % 4 * 64, i // 4 * 64
        left, top, right, bottom = sheet.crop((x, y, x + 64, y + 64)).getbbox()
        if min(left, top) < 1 or max(right, bottom) > 63:
            raise ValueError(f"Missing sampling gutter around tile {i}")
        out.write(f"    {{ {x+left}, {y+top}, {x+right}, {y+bottom} }},\n")
    out.write("};\nconstexpr uint8_t kPixels[] = {\n")
    pixels = sheet.tobytes("raw", "BGRA")
    for start in range(0, len(pixels), 32):
        out.write(",".join(map(str, pixels[start:start+32])) + ",\n")
    out.write("};\n")
