"""GameCube textures, with our own CMPR encoder: bti.py's takes the two most distant colors per block, which smudges
sharp edges.
"""
import struct
from io import BytesIO
from itertools import combinations
from pathlib import Path

import numpy as np
import PIL
from PIL import Image

from geckokit.cache import cached
from geckokit.graphics import bti
from geckokit.graphics.bti import ImageFormat

RGB565 = np.array([31, 63, 31])
BTI_WRAP = 6
BTI_END = bytes.fromhex("0101000001000000" "00000020")  # the rest of a one-picture header
SOURCE = Path(__file__).read_bytes()     # part of the cache keys


def rgb5a3_to_rgba(value):
    if value & 0x8000:
        return ((value >> 10 & 31) * 255 // 31, (value >> 5 & 31) * 255 // 31, (value & 31) * 255 // 31, 255)
    return ((value >> 8 & 15) * 255 // 15, (value >> 4 & 15) * 255 // 15, (value & 15) * 255 // 15,
            (value >> 12 & 7) * 255 // 7)


def rgb5a3(r, g, b, a):
    """Works on numbers or whole int arrays."""
    def bits(value, count):
        return (value * ((1 << count) - 1) + 127) // 255

    opaque = 0x8000 | bits(r, 5) << 10 | bits(g, 5) << 5 | bits(b, 5)
    translucent = bits(a, 3) << 12 | bits(r, 4) << 8 | bits(g, 4) << 4 | bits(b, 4)
    return np.where(a >= 224, opaque, translucent)


def tiled(pixels, across, down):
    height, width = pixels.shape
    return pixels.reshape(height // down, down, width // across, across).swapaxes(1, 2).tobytes()


def bti_file(image, image_format):
    """RGB5A3 or IA4, its size a multiple of the tile size."""
    r, g, b, a = np.asarray(image.convert("RGBA")).astype(int).transpose(2, 0, 1)
    if image_format == ImageFormat.RGB5A3:
        data = tiled(rgb5a3(r, g, b, a).astype(">u2"), 4, 4)
    else:
        assert image_format == ImageFormat.IA4, image_format
        data = tiled(((a * 15 + 127) // 255 << 4 | ((r + g + b) * 15 + 382) // 765).astype(np.uint8), 8, 4)
    return struct.pack(">BBHH", image_format.value, 2, *image.size) + bytes(14) + BTI_END + data


def cmpr_picture(data, width, height):
    """Decodes CMPR, rounded so a texture stays the same when it's encoded again."""
    across, down = (width + 7) // 8, (height + 7) // 8
    words = np.frombuffer(data, ">u2", across * down * 16).reshape(-1, 4).astype(int)

    def rgb(color):
        return np.stack([((color >> 11 & 31) * 255 + 15) // 31, ((color >> 5 & 63) * 255 + 31) // 63,
                         ((color & 31) * 255 + 15) // 31], 1)

    first, second = rgb(words[:, 0]), rgb(words[:, 1])
    four = (words[:, 0] > words[:, 1])[:, None]
    third = np.where(four, (2 * first + second) // 3, (first + second) // 2)
    fourth = np.where(four, (first + 2 * second) // 3, 0)
    alpha = np.full((len(first), 4, 1), 255)
    alpha[:, 3, 0] = np.where(four[:, 0], 255, 0)
    palette = np.concatenate([np.stack([first, second, third, fourth], 1), alpha], 2)
    indexes = (words[:, 2] << 16 | words[:, 3])[:, None] >> np.arange(30, -1, -2) & 3
    blocks = palette[np.arange(len(first))[:, None], indexes].reshape(down, across, 2, 2, 4, 4, 4)
    rows = blocks.transpose(0, 2, 4, 1, 3, 5, 6).reshape(down * 8, across * 8, 4)
    return Image.fromarray(rows[:height, :width].astype(np.uint8))


def picture(file):
    texture = bti.BTI(BytesIO(file))
    if file[0] == ImageFormat.CMPR.value:
        return cmpr_picture(file[struct.unpack(">I", file[0x1C:0x20])[0]:], texture.width, texture.height)
    return texture.render().convert("RGBA")


def conformed(file, size, image_format):
    """The BTI file in that size and format, re-encoded only if needed. The wrap bytes are zeroed either way, or
    Nintendont shows it wrong."""
    if file[0] == image_format.value and struct.unpack(">HH", file[2:6]) == size:
        return file[:BTI_WRAP] + bytes(2) + file[BTI_WRAP + 2:]
    return bti_file(picture(file).resize(size, Image.LANCZOS, reducing_gap=3.0), image_format)


def fit(pixels, opaque, ends):
    """Error and color index per pixel if each block gets these two 565 colors."""
    a, b = (ends[:, k] << [3, 2, 3] | ends[:, k] >> [2, 4, 2] for k in (0, 1))
    clear = ~opaque.all(1)[:, None]
    # The GameCube mixes the colors in between as 5/8 and 3/8, not as 2/3 and 1/3 like DXT1
    colors = np.stack([a, b, np.where(clear, (a + b) >> 1, (5 * a + 3 * b) >> 3), (3 * a + 5 * b) >> 3], 1)
    distance = ((pixels[:, :, None] - colors[:, None]) ** 2).sum(3)
    distance[clear[:, 0], :, 3] = 1 << 30
    distance[~opaque] = 0
    index = np.where(opaque, distance.argmin(2), 3)
    return distance.min(2).sum(1), index


def block_colors(pixels, opaque):
    """pixels is (n, 16, 3), opaque (n, 16)."""
    own = np.round(pixels * RGB565 / 255).astype(int)
    ends = own[:, :2].copy()
    error = fit(pixels, opaque, ends)[0]

    def attempt(which, trial):
        """Keeps trial where it lowers the error and returns those blocks."""
        new = fit(pixels[which], opaque[which], trial)[0]
        better = new < error[which]
        ends[which[better]], error[which[better]] = trial[better], new[better]
        return which[better]

    def nudged(which, k, channel, step):
        trial = ends[which]
        trial[:, k, channel] = np.clip(trial[:, k, channel] + step, 0, RGB565[channel])
        return trial

    # The best pair of the block's own colors, then nudge each channel a step while that lowers the error
    which = np.arange(len(pixels))
    for i, j in combinations(range(16), 2):
        attempt(which, own[:, [i, j]])
    while len(which):
        which = np.unique(np.concatenate([attempt(which, nudged(which, k, channel, step))
                                          for k in (0, 1) for channel in range(3) for step in (-1, 1)]))
    # The larger color first means four colors, the smaller first three and transparent
    packed = (ends << [11, 5, 0]).sum(2)
    clear = ~opaque.all(1)
    swap = np.where(clear, packed[:, 0] > packed[:, 1], packed[:, 0] < packed[:, 1])
    ends[swap], packed[swap] = ends[swap, ::-1], packed[swap, ::-1]
    bits = (fit(pixels, opaque, ends)[1] << np.arange(30, -1, -2)).sum(1)
    return packed[:, 0], packed[:, 1], bits


def blocks(image):
    """As (n, 16, 4)."""
    w, h = image.size
    pixels = np.asarray(image.convert("RGBA")).astype(int)
    return pixels.reshape(h // 4, 4, w // 4, 4, 4).swapaxes(1, 2).reshape(-1, 16, 4)


def store(data, indices, width, pixels):
    """CMPR stores 8x8 tiles of four 4x4 blocks of 8 bytes."""
    y, x = np.divmod(indices, width // 4)
    offsets = (y // 2 * (width // 8) + x // 2) * 32 + (y % 2 * 2 + x % 2) * 8
    for offset, color0, color1, bits in zip(offsets, *block_colors(pixels[..., :3], pixels[..., 3] >= 128)):
        struct.pack_into(">HHI", data, offset, color0, color1, bits)


def cmpr(image):
    def make():
        data = bytearray(image.width * image.height // 2)
        pixels = blocks(image)
        store(data, np.arange(len(pixels)), image.width, pixels)
        return bytes(data)

    return cached("cmpr", [SOURCE, np.__version__.encode(), PIL.__version__.encode(), repr(image.size).encode(),
                           image.convert("RGBA").tobytes()], make)

