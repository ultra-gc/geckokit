"""A C header with a font and pictures for a crash screen, which draws straight into the XFB, since no archive can be
read after a crash. FONT is Spleen 8x16 (BSD, fonts/LICENSE.spleen).
"""
from pathlib import Path

from PIL import Image

from geckokit.code import c_list

FONT = Path(__file__).with_name("fonts") / "spleen-8x16.bdf"


def bdf(path):
    letters, code, rows = {}, None, None
    for line in path.read_text().splitlines():
        if line.startswith("ENCODING "):
            code = int(line.split()[1])
        elif line == "BITMAP":
            rows = []
        elif line == "ENDCHAR":
            letters[code], rows = rows, None
        elif rows is not None:
            rows.append(int(line, 16))
    return letters


def ycbcr(rgb):
    """BT.601, as the XFB has it."""
    r, g, b = rgb
    y = round(16 + (65.738 * r + 129.057 * g + 25.064 * b) / 256)
    cb = round(128 + (-37.945 * r - 74.494 * g + 112.439 * b) / 256)
    cr = round(128 + (112.439 * r - 94.154 * g - 18.285 * b) / 256)
    return y << 16 | cb << 8 | cr


def quantized(picture, colors):
    """Few colors, every pixel transparent or opaque."""
    picture = picture.convert("RGBA")
    opaque = picture.getchannel("A").point(lambda alpha: 255 if alpha >= 128 else 0)
    picture = picture.convert("RGB").quantize(colors, Image.Quantize.MEDIANCUT).convert("RGB")
    picture.putalpha(opaque)
    return picture


def header(font_path, page, pictures):
    """The header with page's colors, the font and the pictures, which get a byte per pixel into CRASH_COLORS (0 where
    it's clear)."""
    font = bdf(font_path)
    font = c_list(c_list(f"{row:#04x}" for row in font[code]) for code in range(32, 127))
    colors, drawn = [None], []
    for name, picture in pictures.items():
        picture = picture.convert("RGBA")
        rows = []
        for y in range(picture.height):
            row = []
            for x in range(picture.width):
                r, g, b, alpha = picture.getpixel((x, y))
                if alpha < 128:
                    row.append("0")
                    continue
                if (r, g, b) not in colors:
                    colors.append((r, g, b))
                row.append(str(colors.index((r, g, b))))
            rows.append(c_list(row))
        drawn.append(f"static const unsigned char CRASH_{name.upper()}[{picture.height}][{picture.width}] = "
                     f"{c_list(rows)};\n")
    assert len(colors) <= 256
    colors = c_list(["0"] + [f"{ycbcr(color):#08x}" for color in colors[1:]])
    return ("".join(f"#define CRASH_{name} {ycbcr(rgb):#08x}\n" for name, rgb in page.items())
            + f"static const unsigned char CRASH_FONT[95][16] = {font};\n"
            + f"static const unsigned int CRASH_COLORS[] = {colors};\n"
            + "".join(drawn))
