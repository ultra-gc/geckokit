// The SD card in a GC Loader, which replaces the drive, through its drive commands (code/gc_loader.h). Written only
// when its firmware writes. Included by storage.c.

#include "gc_loader.h"                  // geckokit/code

#define GC_LOADER_PART 64               // sectors per read
#define GC_LOADER_WAIT 1000             // milliseconds for the inquiry, short in case there's no drive at all

static u32 s_image_bytes;               // the image's size, for the last piece; set by fat.c

static bool gc_loader_sectors(u32 sector, u32 count, u8* to)
{
    while (count)
    {
        const u32 part = count < GC_LOADER_PART ? count : GC_LOADER_PART, bytes = part * ISO_SECTOR;
        if (!drive_command(GC_LOADER_READ, sector, bytes, to, bytes, COMMAND_WAIT))
        {
            return 0;
        }
        sector += part;
        count -= part;
        to += bytes;
    }
    return 1;
}

// A GC Loader whose card has a partition table or boot sector; never in Wii mode
static bool gc_loader_start(const Storage* const storage)
{
    static u8 drive[32] __attribute__((aligned(32)));
    (void)storage;
    if (s_wii || !drive_command(GC_LOADER_INQUIRY, 0, sizeof(drive), drive, sizeof(drive), GC_LOADER_WAIT) ||
        (u32)(drive[4] << 24 | drive[5] << 16 | drive[6] << 8 | drive[7]) != GC_LOADER_DATE)
    {
        return 0;
    }
    s_card.writes = drive[GC_LOADER_WRITES] == 'w';
    return gc_loader_sectors(0, 1, s_bounce) && s_bounce[510] == 0x55 && s_bounce[511] == 0xAA;
}

static void gc_loader_stop(void)
{
}

static bool gc_loader_ask(const u32 command, const u32 first, const u32 second, const u32 answer)
{
    return drive_command(command, first, second, 0, 0, COMMAND_WAIT) && DI[DI_ANSWER] == answer;
}

// A sector at a time, as Swiss writes them: send it, then write it
static bool gc_loader_write(u32 sector, u32 count, const u8* from)
{
    for (; count; --count, ++sector, from += ISO_SECTOR)
    {
        memcpy(s_bounce, from, ISO_SECTOR);
        if (!s_card.writes || !drive_transfer(GC_LOADER_BUFFER, 0, 0, s_bounce, ISO_SECTOR, 1, COMMAND_WAIT) ||
            !gc_loader_ask(GC_LOADER_WRITE, sector, 0, 0))
        {
            return 0;
        }
    }
    return 1;
}

static const Provider GC_LOADER = {ISO_GC_LOADER,  gc_loader_start, gc_loader_sectors, gc_loader_write,
                                   gc_loader_stop, s_bounce,        ISO_SECTOR,        0};

// Has the drive serve the image in s_runs as its disc, mapped as Swiss does: the first answer is 0, then each piece's
// is nonzero until the last
static bool gc_loader_map(void)
{
    if (!s_runs.count || s_runs.count > GC_LOADER_PIECES || !gc_loader_ask(GC_LOADER_MAP, 0, s_runs.count, 0))
    {
        return 0;
    }
    u32 offset = 0;
    for (u32 i = 0; i < s_runs.count; ++i)
    {
        const bool last = i + 1 == s_runs.count;
        u32 bytes = s_runs.runs[i].count * ISO_SECTOR;
        bytes = last && s_image_bytes - offset < bytes ? s_image_bytes - offset : bytes;
        if (!drive_command(offset, bytes, s_runs.runs[i].sector, 0, 0, COMMAND_WAIT) || (DI[DI_ANSWER] == 0) != last)
        {
            return 0;
        }
        offset += bytes;
    }
    return gc_loader_ask(GC_LOADER_DISC, 0, 0, 0);
}
