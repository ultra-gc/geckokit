// A USB drive, through usb.h; only in Wii mode. Its descriptor and device list stay for the game. It stays awake
// between storage_close and the next open, since a hard disk would spin down. leave() and the program (before a new
// search and before the game) put it to sleep with usb_close(). Included by storage.c.

static bool usb_start(const Storage* const storage)
{
    (void)storage;
    return s_wii && usb_open();
}

static void usb_keep(void)
{
}

static const Provider USB = {ISO_USB, usb_start, usb_read, usb_write, usb_keep, ISO_BOUNCE, ISO_BOUNCE_SIZE, 0};
