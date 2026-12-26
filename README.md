# Geckokit

Tools to build and test GameCube mods. Geckokit compiles a mod's C code into the game's `main.dol`, checks every hook
against the retail disc, and writes a new disc without extracting the ISO. It also has the helpers for a `boot.dol`
that patches the untouched disc in memory, and runs automated tests in Dolphin with Python scripting.

It's an unofficial project without any ties to Nintendo, and it comes without games. You need your own copy of a game to
use it. We don't support piracy.

Geckokit has no game-specific code. Each game repo includes it as the submodule `geckokit/`:

- [mkdd-ultra](https://github.com/ultra-gc/mkdd-ultra): Double Dash Ultra
- [strikers-ultra](https://github.com/ultra-gc/strikers-ultra): Super Mario Strikers Ultra

## Setup

It runs on macOS and in Git Bash on Windows, with Python 3.12 or newer, git, curl and 7-Zip.

```bash
git submodule add https://github.com/ultra-gc/geckokit.git geckokit
geckokit/setup.sh devkit dolphin dolphin-scripting
```

`setup.sh` makes a venv in `tools/venv` from `requirements.txt` and installs the tools you name, each at a fixed
version. A tool is only reinstalled when its version changes, and anything missing to install them is listed at the
end.

- `devkit`: devkitPPC r41, the compiler. Another version makes a different DOL. It's an Intel build, so Apple
  Silicon needs Rosetta.
- `dolphin`: Dolphin 2609, portable in `tools/` on Windows. On the Mac it uses yours in `/Applications`.
- `dolphin-scripting`: Felk's Dolphin with Python scripting, for the tests. Built from
  [ultra-gc/dolphin-scripting](https://github.com/ultra-gc/dolphin-scripting).
- `ghidra`: Ghidra with Cuyler's GameCube Loader, see below.

`tools/`, `iso/` and `reference/` are in the game repo and gitignored. If the folder above the game repo has a
`tools/`, the three folders there are used instead, so several repos can share them. `GAMECUBE_HOME` points at such
a folder explicitly.

## Using it in a game repo

The game's script (`ultra.sh`, `strikers.sh`) starts with `source "$(dirname "$0")/geckokit/env.sh"`. That sets
`$tools`, `$iso`, `$reference`, `$build`, the Dolphin paths (`$dolphin`, `$dolphin_user`, `$dolphin_tool`) and `py`,
the venv's Python with `geckokit` on its path, plus shell helpers such as `check_iso`, `stale` and `fetch_reference`.

The game's `dol_patch.py` builds its C code into the DOL:

```python
from geckokit import code

SOURCE = Path(__file__).with_name("src")
SYMBOLS = code.symbols(SOURCE)          # the game's names from src/game.ld

hooks = code.hooks(SOURCE)
with code.workspace(retail_dol, SOURCE) as dol:
    dol, variables = code.build(dol, "ultra.c", SYMBOLS, hooks, ARENA, ARENA_INSTRUCTIONS)
```

`ARENA` is where the code goes (the game's `__ArenaLo`) and `ARENA_INSTRUCTIONS` maps each lis/addi pair in `OSInit`
that sets the arena to its retail value; the build moves the arena past the code. `code.payload` turns the result into
a payload for `boot.dol`.

The C code includes `geckokit.h` and puts each hook on its own line above the function it jumps to:

```c
CALL_HOOK(0x80012340, Class__method, my_hook)   // the bl at that address calls my_hook instead
void my_hook(Class* self) { ... }
```

| Hook | What it changes |
|---|---|
| `CALL_HOOK(address, original, to)` | the `bl` to `original` at address calls `to` instead |
| `ENTRY_HOOK(address, instruction, original, to)` | a `b to` at the entry of `original`, which `to` can still call |
| `VTABLE_HOOK(address, original, to)` | the vtable slot at address, which holds `original`, gets `to` |
| `BRANCH_HOOK(address, instruction, to)` | a `b to` at address; `to` jumps back to `<to>_return` |
| `LINK_HOOK(address, instruction, to)` | a `bl to` at address |
| `WORD_HOOK(address, instruction, word)` | the word at address becomes `word` |
| `CODE_HOOK(address, instruction)` | a `CodeWord` table entry for a word the code changes at run time |

The build fails when the retail word at an address isn't what the hook says. Every `.c` file must be included by the
main one, hooks can't be in headers, and variables need `STATE`, since the section has no `.bss`. `FIELD` and `SIZE`
describe the fields of a game class. f14 to f31 are left alone, as the games keep paired singles there.

## Contents

- `geckokit.code` builds the C code into the DOL and applies the hooks. `code.payload` packs a build as the code plus
  the bytes it changes, for `boot.dol`. `code.same` lists the functions that differ from a commit's build. A game's C
  code can include the headers in `code/`: `inflate.h` (deflate, as in a ZIP), `wii.h` and `wii_game.h` (Wii mode),
  `ios.h`, `sdio.h`, `usb.h` and `spi_sd.h` (SD cards and USB drives), `iso.h` (a disc image on a card), `dvd.h`,
  `exi.h`, `gc_loader.h` and `divide.h`.
- `geckokit.loader` has the helpers for a game's `boot.dol`, see below.
- `geckokit.disc`: `Disc` is a retail ISO with a folder of changed files over it, written as a new ISO. `rarc` reads
  and writes archives, `banner` the banner, `usage` shows how full an ISO is. `disc.same` compares an ISO file by file
  with a manifest of another. See `docs/disc.md`.
- `geckokit.graphics`: `bti` (LagoLunatic's, MIT), `gx` with our CMPR encoder, `crash_art` for a crash screen's C
  header.
- `geckokit.audio`: `stream` reads and writes AST music, with our ADPCM encoder.
- `geckokit.dolphin` runs a disc with a test script in the scripting Dolphin. `dolphin.card` makes an SD card image,
  `dolphin.lan` connects the Broadband Adapters of several Dolphins.
- `geckokit.cache` keeps slow results in `build/cache` under a hash of their input and code.
- `geckokit.fetch` fetches the third-party files in a game's `third-party.json`, pinned by SHA-256. Each host is a
  module in `fetch.sources`.

`docs/disc.md` explains how a disc is built and the tricks the games use, `docs/hardware.md` covers playing on a
GameCube or Wii. `research/` has `ppc.py` (a disassembler for a few words of a DOL), `arc_file.py` and the Ghidra
scripts.

## boot.dol

A game's `boot.dol` boots the untouched disc, or an image of it on a card, and patches the game's payload in, on a
GameCube or in Wii mode from the Homebrew Channel. The game writes the program (MKDD's and Strikers' are their
`ultra/loader/loader.c`): it defines `boot()`, decides what to look for and which page to show, and includes the
helpers it needs from `geckokit/loader/`:

| File | What |
|---|---|
| `base.c` | types, `memcpy` and `memset`, time and the caches; included first |
| `drive.c` | the drive through its registers |
| `storage.c` | the cards: the Wii's SD slot, a USB drive, SD adapters over SPI and a GC Loader's card |
| `dol.c` | this DOL's path and the payload, checked and applied |
| `fat.c` | FatFs on a card, finding the game's image and its sector runs |
| `wii.c` | Wii mode setup |
| `boot.c` | finding the game and starting it through its apploader |
| `pad.c`, `menu.c` | the pads, a menu cursor, RESET and watching the drive |
| `video.c`, `canvas.c` | 480p or 480i video and drawing on it; `art.py` makes the letters and pictures |
| `ini.c` | small helpers for reading an ini file |

The program's own header defines `GAME_ID` and `ISO_FOLDER` (the DOL's folder on a card). `loader.build()` compiles it
with these helpers and the game's copy of FatFs R0.16 into a DOL with the payload at its end. See `docs/hardware.md`.

## Ghidra project for a game

For functions the decompilation doesn't have, `geckokit/setup.sh ghidra` installs Ghidra with Cuyler's GameCube Loader.
It needs a JDK 21, and on Apple Silicon also Xcode's C compiler. Then once, from the game repo:

```bash
source geckokit/env.sh
mkdir -p build/scratch/ghidra
py -m geckokit.disc read "$iso/<retail>.iso" sys/main.dol build/scratch/ghidra/retail.dol
"$tools"/ghidra/*/support/analyzeHeadless build/scratch/ghidra game -import build/scratch/ghidra/retail.dol \
  -loader GameCubeLoader -loader-autoloadMaps false -scriptPath geckokit/research/ghidra \
  -postScript ApplyNames.java <names>...
```

The names are the decompilation's `symbols.txt` (Strikers: `reference/smstrikers-decomp/config/G4QE01/symbols.txt`)
and the game's `game.ld`. The MKDD decompilation only has PAL names, so for the USA DOL use mkdd-ultra's
`research/ghidra-names.txt` and `ultra/src/game.ld`. After that, `-process retail.dol -noanalysis -scriptPath
geckokit/research/ghidra -postScript Decompile.java <out.c> <address or name>...` writes the decompiled C. `ListAt`,
`RefsTo`, `Funcs` and `FindText` are run the same way.

## Contributing

Bug reports and pull requests are welcome, see [CONTRIBUTING.md](CONTRIBUTING.md).

## License

GPLv3 (`LICENSE`). `geckokit/graphics/bti.py` keeps LagoLunatic's MIT notice and `graphics/fonts/` the Spleen font's
BSD license.
