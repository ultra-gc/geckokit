// The cards a boot.dol can read, one file per kind (the providers), which one is open, and what was found on each.

#include "spi_sd.h"
#include "iso.h"
#include "sdio.h"
#include "usb.h"

typedef struct Storage Storage;

// A kind of card. sectors works between open and close, and open fills in the rest of s_card; iso_read gets bounce
// and direct.
typedef struct
{
    u8 id;                              // in the handoff (iso.h)
    bool (*open)(const Storage* storage);
    bool (*sectors)(u32 sector, u32 count, u8* to);
    bool (*write)(u32 sector, u32 count, const u8* from);   // 0 for a card the loader doesn't write
    void (*close)(void);
    u8* bounce;
    u32 bounce_size;
    bool direct;                        // whole sectors may go straight into the target
} Provider;

struct Storage
{
    const Provider* provider;
    u8 channel, device;
};

static u8 s_bounce[ISO_SECTOR] __attribute__((aligned(32)));    // a sector for reads into a buffer DMA can't take
static IsoCard s_card;                  // the open card, which its provider fills in
static IsoRuns s_runs;                  // the image's runs when booting from a card, and this DOL's card

#include "wii_slot.c"
#include "usb.c"
#include "sd_adapter.c"
#include "gc_loader.c"

// The Wii's slot and USB, then the SD adapters (SP2, slot B, slot A, SP1, in the order MKDD's game code checks them),
// then a GC Loader
static const Storage STORAGES[] = {
    {&WII_SLOT, 0, 0}, {&USB, 0, 0}, {&SD_ADAPTER, 2, 0}, {&SD_ADAPTER, 1, 0}, {&SD_ADAPTER, 0, 0}, {&SD_ADAPTER, 0, 2},
    {&GC_LOADER, 0, 0},
};

#define STORAGE_COUNT (int)(sizeof(STORAGES) / sizeof(STORAGES[0]))

// What the last look found on each, for the storage page
enum
{
    FOUND_CARD = 1,
    FOUND_FAT = 2,
    FOUND_DOL = 4,
    FOUND_GAME = 8,
};

static u8 s_found[STORAGE_COUNT];

static const Storage* s_storage;

static bool storage_sectors(const u32 sector, const u32 count, u8* const to)
{
    return s_storage->provider->sectors(sector, count, to);
}

static bool storage_open(const Storage* const storage)
{
    s_storage = storage;
    s_card = (IsoCard){storage->provider->id, storage->channel, storage->device, 0, 0};
    const bool opened = storage->provider->open(storage);
    s_found[storage - STORAGES] |= opened ? FOUND_CARD : 0;
    return opened;
}

static void storage_close(void)
{
    if (s_storage)
    {
        s_storage->provider->close();
    }
}
