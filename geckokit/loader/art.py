"""Pictures for a boot.dol program as C for its header: letters from a font with a dark outline, which canvas.c shades
from top to bottom, and pictures drawn bigger and scaled down.
"""
import math

import numpy as np
from PIL import Image, ImageDraw, ImageFont

from geckokit.code import c_list
from geckokit.graphics.crash_art import ycbcr

TIMES = 8                               # drawn this much bigger, then scaled down
FIRST, LAST = 32, 95                    # space to underscore; canvas.c draws small letters as capitals


def drawable(text):
    """Whether canvas.c has letters for all of text."""
    return all(FIRST <= ord(c) <= LAST for c in text.upper())


def outline_of(height):
    return max(2, round(0.1 * height))


def font_at(path, capitals):
    """The font with capitals TIMES times capitals high."""
    probe = ImageFont.truetype(path, 1000)
    _, top, _, bottom = probe.getbbox("H", anchor="ls")
    return ImageFont.truetype(path, round(1000 * capitals * TIMES / (bottom - top)))


def shrunk(mask):
    height, width = mask.shape
    return mask.reshape(height // TIMES, TIMES, width // TIMES, TIMES).mean((1, 3))


def letters(path, name, height, slant=0):
    """One size of letters: per letter its width, where it starts from the pen, its advance and its pixels, a byte
    each with the fill's opacity in the high four bits and the outline's in the low ones. All letters are as high as
    the cell; the capitals with their outline start at CAP_TOP in it. slant leans them right by that many pixels per
    pixel above the baseline, for a font without italics. Also returns a function that measures a line."""
    outline = outline_of(height)
    capitals = height - 2 * outline
    font = font_at(path, capitals)
    above, below = outline + math.ceil(0.25 * capitals), outline + math.ceil(0.35 * capitals)
    cell, baseline = above + capitals + below, above + capitals
    table, pixels = [], []
    for code in range(FIRST, LAST + 1):
        c = chr(code)
        advance = font.getlength(c) / TIMES
        left, _, right, _ = font.getbbox(c, anchor="ls", stroke_width=outline * TIMES)
        # Room for the lean: the top moves right, what hangs below the baseline left
        lean_left, lean_right = math.ceil(slant * (cell - baseline)), math.ceil(slant * baseline)
        start = math.floor(left / TIMES) - lean_left
        width = max(1, math.ceil(right / TIMES) + lean_right - start)
        size = (width * TIMES, cell * TIMES)
        fill, edge = Image.new("L", size), Image.new("L", size)
        at = (-start * TIMES, baseline * TIMES)
        ImageDraw.Draw(fill).text(at, c, font=font, fill=255, anchor="ls")
        ImageDraw.Draw(edge).text(at, c, font=font, fill=255, anchor="ls", stroke_width=outline * TIMES)
        if slant:
            lean = (1, slant, -slant * baseline * TIMES, 0, 1, 0)
            fill, edge = (image.transform(size, Image.AFFINE, lean, Image.BICUBIC) for image in (fill, edge))
        fill = np.round(shrunk(np.asarray(fill, float)) * 15 / 255).astype(int)
        edge = np.round(shrunk(np.asarray(edge, float)) * 15 / 255).astype(int)
        if c == " ":
            width, fill, edge = 0, fill[:, :0], edge[:, :0]
        table.append(c_list([str(width), str(start), str(round(advance)), str(len(pixels))]))
        pixels += [f"{f << 4 | e:#04x}" for f, e in zip(fill.flatten(), edge.flatten())]
    return (f"#define {name}_CELL {cell}\n#define {name}_CAP_TOP {above - outline}\n"
            f"#define {name}_CAP_HEIGHT {height}\n"
            f"static const Letter {name}_LETTERS[{LAST - FIRST + 1}] = {c_list(table)};\n"
            f"static const u8 {name}_PIXELS[{len(pixels)}] = {c_list(pixels)};\n"), \
        lambda text: sum(round(font.getlength(c) / TIMES) for c in text.upper() if drawable(c))


def drawn(width, height, draw):
    """A picture drawn TIMES bigger by draw(ImageDraw, scale) and scaled down."""
    big = Image.new("RGBA", (width * TIMES, height * TIMES))
    draw(ImageDraw.Draw(big), TIMES)
    return big.resize((width, height), Image.LANCZOS)


def picture(name, image):
    """Opacity in the high byte, then the color as the XFB has it."""
    rows = []
    for y in range(image.height):
        row = []
        for x in range(image.width):
            r, g, b, alpha = image.getpixel((x, y))
            row.append(f"{alpha << 24 | (ycbcr((r, g, b)) if alpha else 0):#010x}")
        rows.append(c_list(row))
    return f"static const u32 {name}[{image.height}][{image.width}] = {c_list(rows)};\n"


def letters_header(path, sizes, slant=0):
    """The C for the letters at each of sizes ({name: height with the outline}) from the font file at path, leaning
    by slant, and per size a function that measures a line in pixels."""
    parts = ["typedef struct\n{\n    u8 width;\n    signed char left;\n    u8 advance;\n    u32 at;\n} Letter;\n",
             f"#define LETTER_FIRST {FIRST}\n#define LETTER_LAST {LAST}\n"]
    widths = {}
    for name, height in sizes.items():
        text, widths[name] = letters(path, name, height, slant)
        parts.append(text)
    return "".join(parts), widths
