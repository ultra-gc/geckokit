// Reads a disc image file on a card through its sector runs. boot.dol finds the runs (fat.c) and writes them into the
// game's handoff variable (code.payload), so the game reads its disc from the card instead of the drive. The card is
// the Wii's SD slot (sdio.h), a USB drive (usb.h) or an SD card over SPI (spi_sd.h); a GC Loader serves an image on
// its card as the disc itself. The handoff also names boot.dol's card, where the game keeps its files, and tells the
// game that boot.dol started it even without runs.

#ifndef GECKOKIT_ISO_H
#define GECKOKIT_ISO_H

#include "ios.h"

#define ISO_SECTOR 512
#define ISO_RUNS 256                    // most fragments of the file
#define ISO_MAGIC 0x49534F32            // ISO2
#define ISO_SIZE 1459978240             // a full GameCube disc, as in Deluxe
#define ISO_SDIO 1                      // the Wii's own slot
#define ISO_SPI 2                       // an SD card over SPI on channel and device
#define ISO_GC_LOADER 3                 // a GC Loader's card, through drive commands; never holds the runs
#define ISO_USB 4                       // a USB drive, the first usb.h finds
#define ISO_BOUNCE ((unsigned char*)0x91004000)     // MEM2, for the Wii's slot and USB
#define ISO_BOUNCE_SIZE 0x8000
#define ISO_PATH 128

typedef struct
{
    unsigned int sector, count;         // on the card
} IsoRun;

typedef struct
{
    unsigned char storage, channel, device;     // 0 for none
    _Bool blocks;                       // SPI: addressed by sector (SDHC and up), not by byte
    _Bool writes;                       // GC Loader: its firmware writes to the card
} IsoCard;

typedef struct
{
    unsigned int magic, count;
    IsoCard image;                      // card with the runs
    IsoCard dol;                        // boot.dol's card, none if it's not on a card we can read (as in Dolphin)
    _Bool emulation_off;                // memory card emulation off in boot.dol's settings: saves on a real card
    char dol_path[ISO_PATH];            // boot.dol's path on that card
    IsoRun runs[ISO_RUNS];              // in file order
} IsoRuns;

typedef _Bool (*IsoSectors)(unsigned int sector, unsigned int count, unsigned char* to);

// Reads size bytes at offset in the image into to. With direct, whole sectors go straight into to, the rest through
// bounce. to is flushed from the cache afterwards, as after a DMA.
static inline _Bool iso_read(const IsoRuns* const iso, const IsoSectors sectors, unsigned char* const bounce,
                             const unsigned int bounce_size, const _Bool direct, unsigned char* to, unsigned int size,
                             unsigned int offset)
{
    while (size)
    {
        unsigned int sector = offset / ISO_SECTOR, run = 0;
        while (run < iso->count && sector >= iso->runs[run].count)
        {
            sector -= iso->runs[run++].count;
        }
        if (run == iso->count)
        {
            return 0;
        }
        const unsigned int skip = offset % ISO_SECTOR, wanted = (skip + size + ISO_SECTOR - 1) / ISO_SECTOR;
        const unsigned int left = iso->runs[run].count - sector;
        if (direct && !skip && size >= ISO_SECTOR)
        {
            const unsigned int count = size / ISO_SECTOR < left ? size / ISO_SECTOR : left;
            if (!sectors(iso->runs[run].sector + sector, count, to))
            {
                return 0;
            }
            ios_flush(to, count * ISO_SECTOR);
            to += count * ISO_SECTOR;
            size -= count * ISO_SECTOR;
            offset += count * ISO_SECTOR;
            continue;
        }
        unsigned int count = left < wanted ? left : wanted;
        count = count < bounce_size / ISO_SECTOR ? count : bounce_size / ISO_SECTOR;
        if (!sectors(iso->runs[run].sector + sector, count, bounce))
        {
            return 0;
        }
        const unsigned int bytes = count * ISO_SECTOR - skip < size ? count * ISO_SECTOR - skip : size;
        __builtin_memcpy(to, bounce + skip, bytes);
        ios_flush(to, bytes);
        to += bytes;
        size -= bytes;
        offset += bytes;
    }
    return 1;
}

#endif
