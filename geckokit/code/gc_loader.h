// A GC Loader's own drive commands, from Swiss's driver. boot.dol sends them through the drive's registers, game code
// through the SDK's disc reads, since the SDK owns the drive.

#ifndef GECKOKIT_GC_LOADER_H
#define GECKOKIT_GC_LOADER_H

#define GC_LOADER_INQUIRY 0x12000000        // the drive's version, 32 bytes
#define GC_LOADER_DATE 0x20196C64           // release date in the inquiry from a GC Loader and compatible drives
#define GC_LOADER_WRITES 9                  // inquiry byte that is 'w' when the firmware writes to the card
#define GC_LOADER_READ 0xB2000000           // card sectors in, by DMA: first sector, then bytes
#define GC_LOADER_BUFFER 0xB9000000         // a sector out to the GC Loader, by DMA
#define GC_LOADER_WRITE 0xBA000000          // writes that sector to the card, answers 0
#define GC_LOADER_MAP 0xB3000001            // disc and piece count, then per piece its image offset, bytes and sector
#define GC_LOADER_DISC 0xB3000002           // the disc the drive serves
#define GC_LOADER_PIECES 40                 // Swiss's limit for an image on a GC Loader

#endif
