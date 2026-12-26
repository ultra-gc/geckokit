# Building a disc

How `geckokit.disc` builds a mod's ISO from a retail ISO without extracting it, and the tricks the games use. Each
section names a file in one of the games that uses it.

## A whole build

A build never changes the retail ISO. It writes the files it changes into a folder laid out like an extracted disc
(the layer), then writes a new ISO from the two. Strikers' `build_strikers` in `strikers.sh` is the shortest example.

```bash
source geckokit/env.sh              # py, $iso, $dolphin
py my_banner.py "$iso/Game (USA).iso" build/layer
py -m geckokit.disc save "$iso/Game (USA).iso" build/Game.iso build/layer
"$dolphin" -b -e build/Game.iso
```

```python
import sys
from geckokit.disc import Disc

disc = Disc(sys.argv[1], sys.argv[2])           # the retail ISO, the layer
header = bytearray(disc.read("sys/boot.bin"))
header[0x20:0x40] = b"My mod".ljust(0x20, b"\0")
disc.write("sys/boot.bin", header)
```

## Reading and writing files

- `Disc(iso, layer).read(path)` reads the layer's file if there is one, else the retail one. Paths are `sys/boot.bin`,
  `sys/bi2.bin`, `sys/apploader.img`, `sys/main.dol` and `files/...` as in the FST.
- `write(path, data)` puts a file in the layer. It removes the old file first, so a hard link into a cache isn't
  written through.
- `python -m geckokit.disc read <iso> <path> <out>` and `save <iso> <out.iso> <layer> [list]` do the same from bash.
- `save` writes boot.bin (with the new DOL and FST offsets), bi2.bin, the apploader, the DOL on a 0x2000 boundary,
  the FST after it, and the files from the next 32 KiB boundary, each aligned to 4 bytes. It writes `<out>.tmp` and
  renames it, so a Dolphin that has the old ISO open keeps reading the old file.
- Not supported: Wii discs, names outside ASCII, two paths that differ only in case, Yaz0. Links and removals
  (below) only exist in the `Disc` that made them, so a later step that needs them makes the same calls.

The steps of a build run one after another on one layer, and a step may read what an earlier one wrote: MKDD's
`skins.py` reads the `MRAM.arc` that `menus.py` changed. So a rebuild starts from an empty layer instead of running a
step over its own output (`build_ultra` in `ultra.sh` empties the layer first).

## Archives, textures and the banner

```python
from geckokit.disc.rarc import Archive
from geckokit.graphics import gx

arc = Archive.from_bytes(disc.read("files/MRAM.arc"))
race2d = Archive.from_bytes(arc["mram/race2d.arc"].getvalue())
arc["mram/race2d.arc"].replace(race2d.to_bytes())
disc.write("files/MRAM.arc", arc.to_bytes())
```

- `rarc` reads and writes RARC archives, without Yaz0.
- `gx.cmpr(image)` encodes CMPR and picks better colors than `bti.py` does, `gx.picture(data)` decodes a BTI file
  and `gx.bti_file(image, format)` makes an RGB5A3 or IA4 one. MKDD's `menus.py` and Strikers' `title_screen.py` use
  them.
- `banner.write(disc, image, texts, name)` writes `opening.bnr` from a 3:1 picture and the names Dolphin and Swiss
  show, and gives the disc the maker code J8 so its save is separate from the retail game's.

## Copies of a folder

`link(path, source)` makes a path read another file's bytes, and `remove(path)` drops a retail file. A copy of a
folder under a name of the same length (`Course/` as `Cours1/`) lets the code switch between the two by changing one
letter in the DOL's path strings, and only the files that differ take up space.

## Data files the code reads

Data that would otherwise grow the DOL can go in a file on the disc, read with the SDK's `DVDOpen`, `DVDReadPrio` and
`DVDClose` after a `DCInvalidateRange`: `disc_read` in MKDD's `src/game.h`. A game's linker leaves out SDK functions the
game never calls, so check its symbols first; Strikers has no `DVDOpen` or `DVDReadPrio`, only `DVDFastOpen` and
`DVDReadAsyncPrio`. The SDK wants the buffer 32-byte aligned (MKDD: `operator_new(size, heap, 32)`), the size a multiple
of 32 and the offset a multiple of 4, so pad the file. Check the heap has room first, since a game stops on a failed
allocation. MKDD reads its label font from `files/mkddu/font.bin` (`src/menus/labels.c`) through
`src/storage/content.c`, which falls back to a card when the disc doesn't have the file. For many blobs, write them
once each and give the code their offsets in a generated header: `skins.py` writes `files/mkddu/skins.bin` and
`dol_patch.py` the offsets in `skins.h`.

## The order on the disc

The outer edge of a disc reads faster, and a seek costs 50 to 125 ms. `save(out, last)` takes a file of
case-insensitive patterns below `files/` and puts those files at the end, in that order. MKDD keeps its list by hand
in `ultra/disc_order.txt`; Strikers makes it from its stadium and character names in `ultra/disc_order.py`.

To find what a game reads and when, run it in the scripting Dolphin with a user folder from `dolphin.user_folder`,
which turns on Dolphin's FileMon log: `user/Logs/dolphin.log` names each file as the game opens it.

- Paths with one source, such as links to one file, share its bytes on the disc.
- The ISO ends at the 32 KiB boundary after its last file. A game reads a whole file rounded up to 32 bytes, and
  Dolphin hangs it on a read past the end of the image.
- A real disc holds 1,459,978,240 bytes (`MAX_SIZE`); `save` fails above it. `python -m geckokit.disc.usage <iso>`
  shows how full an ISO is, per folder.

## Checking a build

- `python -m geckokit.code.same` (`ultra.sh same`) builds the DOL of a commit and of the working tree and lists the
  functions that differ.
- `python -m geckokit.disc.same <iso> <manifest> [--keep]` (`ultra.sh same --disc`) compares an ISO with a kept
  manifest, file by file and as a whole, so a changed order or lost sharing shows up as well.
- A disc that boots in Dolphin can still fail on a console, which is stricter with memory and timing; see
  `hardware.md`.

## Build caches

`cached(kind, parts, make)` in `geckokit.cache` keeps the bytes `make()` returns in `build/cache/<kind>/`, under an md5
of `parts`: the input and the whole source of the code that makes it, plus the numpy and Pillow versions where they
matter. `gx.cmpr` uses it, and MKDD keeps its track stats, voices and lettering there. `build/cache` can be deleted at
any time. MKDD keeps its encoded music separately in `build/ultra/music/`, under a key of its input and code.
