"""The banner of a disc and the names Dolphin and Swiss show: write(disc, picture, texts, name)."""
from PIL import Image

from geckokit.graphics.bti import ImageFormat
from geckokit.graphics.gx import bti_file

MAKER = b"J8"
# Per language: name, maker, full title, full maker and description, as offset and size
TEXTS = ((0x00, 0x20), (0x20, 0x20), (0x40, 0x40), (0x80, 0x40), (0xC0, 0x80))


def write(disc, image, texts, name):
    """image is 3:1; texts are the name, maker, full title, full maker and description. Our maker code in boot.bin
    keeps the save separate from the stock game's."""
    small = image.convert("RGBA").resize((96, 32), Image.LANCZOS)
    bnr = bytearray(disc.read("files/opening.bnr"))
    assert bnr[:4] in (b"BNR1", b"BNR2"), "not a banner"
    bnr[0x20:0x1820] = bti_file(small, ImageFormat.RGB5A3)[0x20:]
    for language in range(1 if bnr[:4] == b"BNR1" else 6):
        for (offset, size), text in zip(TEXTS, texts, strict=True):
            start = 0x1820 + language * 0x140 + offset
            raw = text.encode("ascii")
            assert len(raw) < size, text
            bnr[start:start + size] = raw.ljust(size, b"\0")
    disc.write("files/opening.bnr", bnr)
    header = bytearray(disc.read("sys/boot.bin"))
    header[4:6] = MAKER
    header[0x20:0x400] = name.encode("ascii").ljust(0x3E0, b"\0")
    disc.write("sys/boot.bin", header)
