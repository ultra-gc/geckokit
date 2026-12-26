// Finds this DOL's card and the game, on a card or in the drive, and loads the game through its apploader.

static bool s_iso;
static const Storage* s_dol_storage;

static bool disc_read(void* const to, const u32 size, const u32 offset)
{
    if (!s_iso)
    {
        return disc_command(DI_READ, to, size, offset);
    }
    const Provider* const provider = s_storage->provider;
    return iso_read(&s_runs, provider->sectors, provider->bounce, provider->bounce_size, provider->direct, to, size,
                    offset);
}

// Finds this DOL's card: the first one with this exact DOL at our path, or as boot.dol in that folder, since Swiss
// passes the path of a data.iso beside it. Its path goes into the handoff. The card is left open and mounted for the
// program's own files.
static inline void dol_find(void)
{
    char given[PATH_SIZE], named[PATH_SIZE];
    const u32 folder = own_path(given);
    memcpy(named, given, folder);
    if (folder + sizeof(DOL_NAME) <= PATH_SIZE)
    {
        memcpy(named + folder, DOL_NAME, sizeof(DOL_NAME));
    }
    else
    {
        named[folder] = 0;
    }
    for (int i = 0; i < STORAGE_COUNT && !s_dol_storage; ++i)
    {
        if (storage_open(&STORAGES[i]))
        {
            const char* const path = dol_here(given) ? given : dol_here(named) ? named : 0;
            if (path)
            {
                s_found[i] |= FOUND_DOL;
                s_runs.dol = s_card;
                memcpy(s_runs.dol_path, path, ISO_PATH);
                s_runs.dol_path[ISO_PATH - 1] = 0;
                s_dol_storage = &STORAGES[i];
            }
        }
        if (!s_dol_storage)
        {
            storage_close();
        }
    }
}

// Finds an image of the game in at most ISO_RUNS pieces, on this DOL's card first, then the others. A game without a
// handoff reads no card itself, so for it only a GC Loader's card is searched, which serves the image as the disc.
static bool iso_find(void)
{
    for (int i = -1; i < STORAGE_COUNT; ++i)
    {
        const Storage* const storage = i < 0 ? s_dol_storage : &STORAGES[i];
        const bool served = storage && storage->provider == &GC_LOADER;
        if (!storage || (i >= 0 && storage == s_dol_storage) || (!payload.handoff && !served))
        {
            continue;
        }
        if (storage_open(storage) && image_find())
        {
            s_found[storage - STORAGES] |= FOUND_GAME;
            s_runs.image = s_card;
            return 1;
        }
        storage_close();
    }
    s_storage = 0;
    return 0;
}

static bool same_id(void)
{
    for (int i = 0; i < ID_SIZE; ++i)
    {
        if (DISC_ID[i] != GAME_ID[i])
        {
            return 0;
        }
    }
    return 1;
}

// Reads the disc's first 32 bytes. On a GameCube it first tries without a reset, as Deluxe does: Swiss leaves the
// drive running, and a reset may drop what it mounted on a GC Loader. Otherwise, and always on a Wii, it resets the
// drive first, as after a cold boot, and waits for it to spin up unless it says it has no disc. No reset after we
// mapped an image on a GC Loader.
static bool drive_start(const bool mapped)
{
    if (!s_wii && disc_command(DI_READ_ID, DISC_ID, 32, 0) && (mapped || same_id()))
    {
        return 1;
    }
    if (mapped)
    {
        return disc_command(DI_READ, DISC_ID, 32, 0);
    }
    if (s_wii)
    {
        wii_drive_reset();
    }
    else
    {
        const u32 reset = *PI_RESET;
        *PI_RESET = (reset & ~PI_DRIVE) | 1;
        wait(RESET_HOLD);
        *PI_RESET = reset | PI_DRIVE | 1;
    }
    wait(RESET_WAIT);
    for (int i = 0; i < ID_TRIES; ++i)
    {
        if (disc_command(DI_READ_ID, DISC_ID, 32, 0))
        {
            return 1;
        }
        if (drive_empty())
        {
            return 0;
        }
        wait(RETRY_WAIT);
    }
    return 0;
}

static void report(const char* const format, ...)
{
    (void)format;
}

// The game's entry, 0 if a read failed
static void* game_load(void)
{
    static u8 head[32] __attribute__((aligned(32)));
    if (!disc_read(head, sizeof(head), APPLOADER))
    {
        return 0;
    }
    const u32* const words = (const u32*)head;
    const u32 entry = words[4], size = words[5] + words[6];
    if (!disc_read(APPLOADER_AT, size, APPLOADER + APPLOADER_CODE))
    {
        return 0;
    }
    forget_code((u32)APPLOADER_AT, (u32)APPLOADER_AT + size);
    Apploader apploader;
    ((void (*)(void*, void*, void*))entry)(&apploader.init, &apploader.next, &apploader.close);
    apploader.init(report);
    void* to;
    u32 length, offset;
    while (apploader.next(&to, &length, &offset))
    {
        if (!disc_read(to, length, offset))
        {
            return 0;
        }
    }
    return apploader.close();
}

static void leave(void)
{
    storage_close();
    usb_close();
    stub_leave();
    *PI_RESET = 0;
    for (;;)
    {
    }
}

// Hands the image's runs and this DOL's card (iso.h) to the game, if its payload has a handoff
static inline void handoff_give(void)
{
    if (payload.handoff)
    {
        s_runs.dol_path[ISO_PATH - 1] = 0;
        s_runs.magic = ISO_MAGIC;
        memcpy(payload.handoff, &s_runs, sizeof(s_runs));
        flush(payload.handoff, sizeof(s_runs));
    }
}

// Starts the game at entry with memory as the IPL leaves it: OSInit's own arena, an NTSC mode for a USA or Japanese
// game, no trace of Swiss, and a retail Wii's console type
static void game_start(void* const entry)
{
    *ARENA_LOW = 0;
    // A USA or Japanese game started from a PAL console
    if ((DISC_ID[3] == 'E' || DISC_ID[3] == 'J') && *TV_MODE != 0 && *TV_MODE != 2)
    {
        *TV_MODE = 0;
        flush((const void*)TV_MODE, 4);
    }
    memset(SWISS_VARS, 0, SWISS_VARS_SIZE);
    flush(SWISS_VARS, SWISS_VARS_SIZE);
    // A leftover probe time would stop the SDK from seeing a memory card for a while
    memset(EXI_PROBED, 0, 8);
    flush(EXI_PROBED, 8);
    if (s_wii && !CONSOLE_TYPE)
    {
        CONSOLE_TYPE = CONSOLE_RETAIL_WII;
        flush((const void*)&CONSOLE_TYPE, 4);
    }
    forget_code(GAME_START, GAME_END);
    ((void (*)(void))entry)();
}
