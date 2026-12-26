# Real hardware

Dolphin is more forgiving with memory and timing than a GameCube, so test a build on hardware early.

## Loading an ISO

- A GC Loader boots Swiss from `boot.iso` on its SD card (`GCLoader/EXTRACT_TO_ROOT.zip` of a Swiss release).
  Swiss lists the ISOs on the card and bypasses the region check.
- On a Wii with GameCube ports (RVL-001), Nintendont plays the same ISOs from SD or USB (https://wii.hacks.guide).
- Swiss calls a trimmed ISO a bad dump ("may be playable") for five seconds, then starts it.
- For "Failed to read FST!" in Swiss, copy the ISO to the card again.

## A DOL beside the retail disc

With the helpers in `geckokit/loader/` a game builds a `boot.dol` that boots the untouched disc and patches the mod in
memory, so a release is one small file plus the player's own ISO. It runs the disc's apploader at 0x81200000 itself.
The loader sits at 0x80900000, where Deluxe's does: above the game and below its screen memory at 0x80C00000 and the
apploader. The Homebrew Channel loads nothing above 0x8132FC00 and calls such a DOL "not a valid Wii application";
Dolphin doesn't check this.

On a GameCube `drive_start` first reads the disc ID without a reset, since Swiss leaves the drive running and a reset
can drop what Swiss mounted on a GC Loader. Otherwise, and always on a Wii, it resets the drive, waits for it to spin
up and reads the disc ID first, which is what a drive expects after a reset. A wrong disc is caught by its ID before
its apploader runs. If the game's DOL differs from the one the payload was made from, nothing gets patched.

The program decides which pages to show. MKDD's and Strikers' show one when there's no disc, the wrong disc or a
changed game, and MKDD's opens a menu when B, X, Y or Z is held at the start. The helpers they use:

- `pad.c` reads the controllers over SI directly. `menu.c` asks the drive for its state every half second, as Deluxe
  does, so a page can start the game once a disc goes in. RESET is read on a GameCube; a Wii reports it to IOS
  instead.
- `stub_leave()` (`code/wii.h`) goes back through the stub at 0x80001800: the Homebrew Channel's, or Swiss's, which
  reloads Swiss.
- `video.c` sets up 672x480 video with the SDK's NTSC timing, since Dolphin starts a DOL with the picture off and Swiss
  may have left another mode on. It's 480p with a component or digital cable, as the game picks it, else interlaced,
  which a PAL console shows as PAL60. Like the game's picture it isn't filtered, and at 672 pixels it's about as wide.
- `screen_hide()` turns the picture off before the game starts, with or without a page. The game's `VIInit` only sets
  up its retrace interrupt from scratch, and it keeps a PAL picture left on by a console at 50 Hz (or by Dolphin with a
  PAL `Core.FallbackRegion`), which the NTSC game's `VIConfigure` then refuses.

Running it:

- Dolphin starts it with `-e boot.dol` and the disc as `Core.DefaultISO`. A DOL has no region, so Dolphin picks the
  memory card folder from `Core.FallbackRegion`; set that to the disc's region.
- Swiss starts a DOL in `apps/<name>/` with the `data.iso` next to it as the disc, on a GC Loader, FlippyDrive or WKF.
- `boot.bin` keeps the retail maker code, so the saves would be the stock game's. The mod gives the memory card its own
  disc ID instead (MKDD: `card_disk_id_ex` in `src/menus/save.c`).
- Dolphin only shows frames made by a GX copy, so tests read the page from memory (the XFB at 0x80C00000).

## The same DOL in Wii mode

The Homebrew Channel starts `boot.dol` in Wii mode under IOS58, with `<ahb_access/>` in `meta.xml` for direct hardware
access. Dolphin starts a DOL in Wii mode if it contains an `mtspr` to HID4 anywhere. `start.S` has one that never runs,
and `wii.c` needs one to map MEM2; `loader.build(..., gamecube_only=True)` leaves both out to test GameCube mode.
`wii_mode()` (`code/wii.h`) checks the CPU and the console type, since a Wii in GameCube mode also reports a Broadway
CPU. `loader/wii.c` then sets things up as Double Dash Deluxe's channel does:

- Clearing AIPPROT bit 0 puts DI, SI, EXI and AI back at 0xCC00xxxx. Clearing bit 18 of the ARM IRQ mask leaves the
  drive interrupt to the game.
- The bus clock at 0x800000F8 is set to 243 MHz.
- HID4 bit 6 (0x02000000) enables BAT4 to BAT7, which the game's `OSInit` doesn't touch; DBAT4 maps 64 MB of MEM2 at
  0x90000000.
- The drive is reset through GPIO bit 4 and RESETS bit 10 instead of the PI. After that a GameCube disc reads through
  the old registers, as in GameCube mode.

The programs also write 0 to AICR (`AI_CONTROL`), which resets the DSP that a libogc program leaves half set up.

In the game, `code/wii_game.h` has the rest:

- A Wii has no ARAM, so the game's ARAM functions use MEM2 at 0x10000000 and the DSP reads it there (MKDD:
  `src/wii.c`). The memory card unlock also gets its ARAM for the DSP code in MEM2.
- `wii_leave()` returns to the Homebrew Channel through its stub, or restarts the Wii through IOS.
- Dolphin writes 32000 Hz in the header of a DOL's DSP audio dump, but it plays at 32028 Hz like a disc.
- Wiis without GameCube ports aren't supported.

## A disc image on an SD card or USB drive

- `iso_find` looks for the game on the SD cards, a GC Loader's card and, in Wii mode, a USB drive, starting with
  `boot.dol`'s card. On each card it searches `boot.dol`'s folder, then everything up to four folders deep. It matches
  an image by its disc ID, takes `.iso` and `.gcm` files, trimmed or whole, as long as every file in the FST is there.
  It passes over an image whose `main.dol` differs where the payload patches it (checked with the same CRC as before
  patching), such as another mod's copy of the game with the same disc ID. A game without a handoff
  (`code.payload`'s) can't read a card itself, so for it only an image on a GC Loader's card is used, which the drive
  then serves as the disc.
- The Homebrew Channel and Swiss put the DOL's path after the `_arg` magic at the entry's fifth byte, as libogc's crt0
  expects. Dolphin passes none, so the loader uses the folder from the game's build (`ISO_FOLDER`, MKDD:
  `/apps/mkddu/`). When Swiss passes a `data.iso` beside the DOL instead, the loader also tries `boot.dol` there.
- `loader/fat.c` reads the card with the game's FatFs (FAT16, FAT32 and exFAT, MBR or GPT) and gets the file's sector
  runs (at most 256) from fast seek. The game reads the image through those runs with `iso.h`. The loader also passes
  on which card `boot.dol` is on (the one where the file at its path holds this payload), since the game keeps its
  files there. Without that card, as in Dolphin without an SD card, the game would start without its own files, so a
  program can ask the player to put `boot.dol` on an SD card or USB drive.
- A USB drive goes through IOS58's `/dev/usb/ven` (`code/usb.h`), as in Deluxe: the first bulk-only SCSI drive with
  512-byte sectors, Test Unit Ready and Inquiry until it answers, Read10 and Write10. In one IOS session only the first
  device list comes back at once; later requests wait for a device to come or go, which `ios.h` can't do while waiting
  for each answer. So the loader asks once after the Homebrew Channel has reloaded IOS, parks the next request with
  IOS (`ios_park`) to notice a drive plugged in later, and leaves the descriptor and list at `USB_WORK` in MEM2 for the
  game. IOS's answer overwrites a request, so a parked one is written again each time.
- `storage.c` keeps what the last search found on each card, and `usb.h` the USB drive's IDs, size or error. MKDD's
  Storage info page shows them with where the saves go and the IOS version, so a photo from a tester shows what went
  wrong.
- The loader can write to a card. MKDD's Settings page has memory card emulation, on by default to keep the game's
  saves on boot.dol's card, off to put them on a real memory card in slot A. It's saved in `settings.ini` in the game's
  folder and handed to the game as `IsoRuns.emulation_off`. `memory_card_there()` tells a memory card in slot A by its
  EXI ID, which is its size in megabits. A GC Loader's card is written as Swiss does when its firmware writes.
- A GC Loader's card is read with its own drive commands (`loader/gc_loader.c`, the numbers from Swiss's driver): `0xB2`
  reads sectors, and the inquiry's release date `0x20196C64` identifies it. An image on that card becomes the disc
  itself: `0xB3` maps its runs (at most 40, as in Swiss) and the drive is never reset afterwards. Byte 9 of the
  inquiry is `w` when the firmware writes, which the handoff passes on (`IsoCard.writes`).
- The game reads that card through the SDK, so its reads queue with the disc's: MKDD's `src/storage/gc_loader.c` turns
  a read in a window past the disc into `0xB2`, and a write into `0xB9` (the sector out) and `0xBA` (write it, answers
  0).
- The game reads its disc from the runs (MKDD: `src/storage/disc_image.c`, as Deluxe does). SPI transfers run on one
  lowest priority thread while the caller sleeps, since the CPU does them itself. IOS requests run on the caller's
  thread: boot.dol polls for IOS's answer, and the game defines `IOS_SLEEPS` and sleeps until IOS's interrupt
  (`ios_wait` in MKDD's `src/wii.c`). Several threads can each have a request with IOS, such as a socket waiting for a
  packet, since each waits for its own answer; a request is handed over with interrupts off. The game's SDK has no
  number for that interrupt (Hollywood's, bit 14 in the PI's cause and mask), so MKDD takes it in a hook before the
  SDK's dispatcher. A failed read is retried every second instead of failing.
- When an image was found but skipped, `fat.c` keeps the reason for the page: compressed (RVZ, WIA, GCZ, CISO, WBFS),
  another region, changed by another mod, cut off, or in too many pieces.

## Limits of a real disc

- A disc holds at most 1,459,978,240 bytes (`MAX_SIZE` in `geckokit.disc`). The GC Loader takes bigger images, but
  stock Nintendont crashes on them.
- No texture packs and no Memory Override, so every texture has to be in the ISO.

## Saves

- A mod with its own maker code (`disc.banner`) has its own game ID and so its own save.
- Swiss with a GC Loader emulates a memory card per region in `swiss/saves/MemoryCardA.USA.raw`, a raw image that
  Dolphin's Memory Card Manager can add a `.gci` to. For a real memory card, use GCMM.
