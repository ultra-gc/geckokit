// The Wii's SD slot, through sdio.h; only in Wii mode. Included by storage.c.

static bool wii_slot_start(const Storage* const storage)
{
    (void)storage;
    return s_wii && sdio_open();
}

static const Provider WII_SLOT = {ISO_SDIO,   wii_slot_start, sdio_read,       sdio_write,
                                  sdio_close, ISO_BOUNCE,     ISO_BOUNCE_SIZE, 0};
