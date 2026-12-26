"""Builds a game's boot.dol, which boots the untouched disc with the game's payload (code.payload) patched in, so a
mod ships as one file. The game writes the program: C that defines boot() (start.S calls it) and includes the helpers
in this folder, which boot the disc or an image of it on a card, on a GameCube or from the Homebrew Channel on a Wii.
Its own header defines GAME_ID and ISO_FOLDER (the DOL's folder on a card), which the helpers use.
"""
import re
import shutil
import struct
import subprocess
import tempfile
from pathlib import Path

from geckokit.code import PAYLOAD, PAYLOAD_MAGIC, run, tool
from geckokit.disc import DOL_SECTIONS, Disc

HERE = Path(__file__).parent
DOL_HEAD = 0x100
DOL_END = struct.Struct(">III")         # bss address and size, entry, after the sections
TITLE_TEXT = 0x1820 + 0x40, 0x40        # the banner's first full title
REGIONS = {"E": "USA", "P": "Europe", "J": "Japan"}    # by the ID's fourth letter
LOADER_END = 0x80C00000                 # video.c's XFB and canvas, then the apploader at 0x81200000
STACK = 0x10000                         # below _start
HBC_START = 0x80003400                  # below this, and from 0x8132FC00 (past LOADER_END), the Homebrew Channel
                                        # says "not a valid Wii application"


def symbols(elf):
    """{name: address} of the loader's global symbols."""
    lines = subprocess.run([tool("nm"), str(elf)], check=True, capture_output=True, text=True).stdout
    return {name: int(address, 16) for address, _, name in re.findall(r"^(\w+) (\w) (\S+)$", lines, re.M)}


def dol(image, address, entry):
    """A DOL with everything in one text section."""
    image += bytes(-len(image) % 32)
    offsets, addresses, sizes = [DOL_HEAD] + [0] * 17, [address] + [0] * 17, [len(image)] + [0] * 17
    head = DOL_SECTIONS.pack(*offsets, *addresses, *sizes) + DOL_END.pack(0, 0, entry)
    return head + bytes(DOL_HEAD - len(head)) + image


def game(iso):
    """The game's ID, its banner's title and its region ("" if not one of REGIONS), from its retail ISO."""
    disc = Disc(iso)
    game_id = disc.read("sys/boot.bin")[:6].decode("ascii")
    start, size = TITLE_TEXT
    title = disc.read("files/opening.bnr")[start:start + size].split(b"\0")[0].decode("latin-1")
    return game_id, title, REGIONS.get(game_id[3], "")


FATFS_FILES = ("ff.c", "ff.h", "diskio.h", "ffunicode.c")   # not ffconf.h, which is ours


def build(program, headers, payload, fatfs, gamecube_only=False):
    """boot.dol from program (the game's C file), with headers ({file name: text}) next to it, the game's FatFs R0.16
    from the folder fatfs, and payload after the code. gamecube_only leaves out the Wii code, so Dolphin starts it in
    GameCube mode, for tests."""
    assert payload[:4] == PAYLOAD_MAGIC and len(payload) >= PAYLOAD.size, "not a payload"
    with tempfile.TemporaryDirectory(prefix="loader_") as work:
        elf, binary = Path(work) / "loader.elf", Path(work) / "loader.bin"
        for name, text in headers.items():
            (Path(work) / name).write_text(text)
        for name in FATFS_FILES:
            shutil.copy(Path(fatfs) / name, work)
        only = ["-DGAMECUBE_ONLY"] if gamecube_only else []
        run(tool("gcc"), "-O1", "-mcpu=750", "-msoft-float", "-msdata=none", "-ffreestanding", "-nostdlib",
            "-fno-zero-initialized-in-bss", "-W", "-Wall", "-Wextra", "-Werror", *only,
            "-I", work, "-I", str(Path(program).parent), "-I", str(HERE), "-I", str(HERE.parent / "code"),
            "-T", str(HERE / "loader.ld"), str(HERE / "start.S"), str(program), "-o", str(elf))
        run(tool("objcopy"), str(elf), str(binary), "-O", "binary")
        names = symbols(elf)
        start, at = names["_start"], names["payload"]
        code = binary.read_bytes()
        assert len(code) <= at - start, "the loader runs into its payload"
        assert HBC_START <= start, "the Homebrew Channel won't load this DOL"
        assert at + len(payload) <= LOADER_END, "the loader runs into the screen's memory"
        _, _, _, _, code_at, code_size, _ = PAYLOAD.unpack_from(payload)
        assert code_at + code_size <= start - STACK, "the game's code runs into the loader"
        return dol(code + bytes(at - start - len(code)) + payload, start, start)
