// Reads the card with FatFs (the game's copy, which __init__.py copies next to our ffconf.h): FAT16, FAT32 and exFAT.
// Finds an image of the game by its contents, not its name, and its sector runs for iso.h, and tells whether a file
// is this DOL. Included by the program after storage.c and dol.c.

#define IMAGE_DEPTH 4                   // folders searched below the root: Deluxe's games/ and three more
#define IMAGE_HEAD 0x440                // the disc header, up to the FST offset
#define IMAGE_DOL 0x420                 // main.dol's offset
#define IMAGE_FST 0x424                 // FST offset and size
#define IMAGE_FST_MOST 0x100000
#define IMAGE_SCRATCH ((u8*)0x81200000) // for the FST, where the apploader goes later

// Why no image was used; the highest reason found wins
enum
{
    IMAGE_NONE,
    IMAGE_PACKED,                       // RVZ and the like
    IMAGE_OTHER,                        // the game for another region
    IMAGE_CHANGED,                      // the game, but its main.dol isn't the one the payload was made from
    IMAGE_CUT,                          // disc files past the end of the image
    IMAGE_PIECES,                       // in more than ISO_RUNS runs
};

#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wsign-compare"
#pragma GCC diagnostic ignored "-Wunused-parameter"
#pragma GCC diagnostic ignored "-Wunused-function"
#pragma GCC diagnostic ignored "-Wredundant-decls"
#include "ff.c"
#include "ffunicode.c"
#pragma GCC diagnostic pop
#include "divide.h"

static FATFS s_fs;
static u8 s_image_head[IMAGE_HEAD] __attribute__((aligned(32)));
static DWORD s_image_map[ISO_RUNS * 2 + 2];   // FatFs cluster map, its length first
static int s_image_problem;
static u8 s_image_other[ID_SIZE];

int memcmp(const void* const a, const void* const b, u32 size)
{
    const u8 *x = a, *y = b;
    for (; size; --size, ++x, ++y)
    {
        if (*x != *y)
        {
            return *x - *y;
        }
    }
    return 0;
}

char* strchr(const char* text, const int letter)
{
    for (; *text != (char)letter; ++text)
    {
        if (!*text)
        {
            return 0;
        }
    }
    return (char*)text;
}

DSTATUS disk_initialize(const BYTE drive)
{
    return drive || !s_storage ? STA_NOINIT : 0;
}

DSTATUS disk_status(const BYTE drive)
{
    return disk_initialize(drive);
}

// The Wii's slot only reads into 32-byte aligned buffers. Sectors past 32 bits (beyond 2 TiB) can't be read.
DRESULT disk_read(const BYTE drive, BYTE* to, LBA_t sector, UINT count)
{
    if (drive || sector + count > 0xFFFFFFFF)
    {
        return RES_PARERR;
    }
    if (!((u32)to & 31))
    {
        return storage_sectors(sector, count, to) ? RES_OK : RES_ERROR;
    }
    for (; count; --count, ++sector, to += ISO_SECTOR)
    {
        if (!storage_sectors(sector, 1, s_bounce))
        {
            return RES_ERROR;
        }
        memcpy(to, s_bounce, ISO_SECTOR);
    }
    return RES_OK;
}

DRESULT disk_write(const BYTE drive, const BYTE* from, LBA_t sector, UINT count)
{
    if (drive || sector + count > 0xFFFFFFFF)
    {
        return RES_PARERR;
    }
    const Provider* const provider = s_storage->provider;
    if (!provider->write)
    {
        return RES_WRPRT;
    }
    if (!((u32)from & 31))
    {
        return provider->write(sector, count, from) ? RES_OK : RES_ERROR;
    }
    for (; count; --count, ++sector, from += ISO_SECTOR)
    {
        memcpy(s_bounce, from, ISO_SECTOR);
        if (!provider->write(sector, 1, s_bounce))
        {
            return RES_ERROR;
        }
    }
    return RES_OK;
}

// Writes have finished when they return, but a USB drive may still cache them
DRESULT disk_ioctl(const BYTE drive, const BYTE command, void* const data)
{
    (void)data;
    if (drive || command != CTRL_SYNC)
    {
        return RES_PARERR;
    }
    if (s_storage->provider == &USB)
    {
        usb_sync();
    }
    return RES_OK;
}

static u32 big(const u8* const at)
{
    return at[0] << 24 | at[1] << 16 | at[2] << 8 | at[3];
}

static char lower(const char letter)
{
    return letter >= 'A' && letter <= 'Z' ? letter + 32 : letter;
}

static bool ends_with(const char* const name, const char* const end)
{
    u32 size = 0, end_size = 0;
    while (name[size])
    {
        ++size;
    }
    while (end[end_size])
    {
        ++end_size;
    }
    for (u32 i = 0; i < end_size; ++i)
    {
        if (end_size > size || lower(name[size - end_size + i]) != end[i])
        {
            return 0;
        }
    }
    return 1;
}

static void problem(const int found)
{
    s_image_problem = found > s_image_problem ? found : s_image_problem;
}

static bool read_at(FIL* const file, void* const to, const u32 size, const u32 at)
{
    UINT got = 0;
    return f_lseek(file, at) == FR_OK && f_read(file, to, size, &got) == FR_OK && got == size;
}

// Whether every disc file is inside the image, so a trimmed image passes and a cut one doesn't
static bool image_whole(FIL* const file, const u32 size)
{
    const u32 fst = big(s_image_head + IMAGE_FST), fst_size = big(s_image_head + IMAGE_FST + 4);
    if (fst_size < 12 || fst_size > IMAGE_FST_MOST || fst > size || fst_size > size - fst ||
        !read_at(file, IMAGE_SCRATCH, fst_size, fst))
    {
        return 0;
    }
    const u32 entries = big(IMAGE_SCRATCH + 8);
    if (entries > fst_size / 12)
    {
        return 0;
    }
    for (u32 i = 1; i < entries; ++i)
    {
        const u8* const entry = IMAGE_SCRATCH + i * 12;
        if (!entry[0] && (big(entry + 4) > size || big(entry + 8) > size - big(entry + 4)))
        {
            return 0;
        }
    }
    return 1;
}

static FIL* s_dol_file;                 // the image whose main.dol in_image reads, and that DOL's offset and header
static u32 s_dol_at;
static u8 s_dol_head[DOL_HEAD];

// The bytes payload_fits asks for, from the image's main.dol
static const u8* in_image(const u32 address, const u32 size)
{
    static u8 bytes[RETAIL_PIECE];
    for (int i = 0; i < DOL_SECTIONS; ++i)
    {
        const u32 offset = big(s_dol_head + i * 4), start = big(s_dol_head + (DOL_SECTIONS + i) * 4);
        const u32 length = big(s_dol_head + (2 * DOL_SECTIONS + i) * 4);
        if (offset && address >= start && address - start + size <= length)
        {
            return read_at(s_dol_file, bytes, size, s_dol_at + offset + address - start) ? bytes : 0;
        }
    }
    return 0;
}

// Whether the image's main.dol has the retail bytes the payload replaces, so another mod's copy of the game is
// skipped
static bool image_retail(FIL* const file)
{
    s_dol_file = file;
    s_dol_at = big(s_image_head + IMAGE_DOL);
    return read_at(file, s_dol_head, DOL_HEAD, s_dol_at) && payload_fits(in_image);
}

// The open file's clusters as sector runs into s_runs
static bool image_runs(FIL* const file)
{
    s_image_map[0] = sizeof(s_image_map) / sizeof(s_image_map[0]);
    file->cltbl = s_image_map;
    if (f_lseek(file, CREATE_LINKMAP) != FR_OK)
    {
        return 0;
    }
    s_runs.count = 0;
    for (const DWORD* run = s_image_map + 1; run[0]; run += 2)
    {
        const LBA_t sector = clst2sect(&s_fs, run[1]);
        if (sector + run[0] * s_fs.csize > 0xFFFFFFFF)
        {
            return 0;
        }
        s_runs.runs[s_runs.count++] = (IsoRun){sector, run[0] * s_fs.csize};
    }
    return 1;
}

// Takes the image at path if it's the game, whole, unchanged where the payload patches it and in at most ISO_RUNS
// pieces; else records the reason in s_image_problem
static bool image_take(const char* const path)
{
    static const char* const PACKED[] = {".rvz", ".wia", ".gcz", ".ciso", ".wbfs"};
    for (u32 i = 0; i < sizeof(PACKED) / sizeof(PACKED[0]); ++i)
    {
        if (ends_with(path, PACKED[i]))
        {
            problem(IMAGE_PACKED);
            return 0;
        }
    }
    FIL file;
    if (!(ends_with(path, ".iso") || ends_with(path, ".gcm")) || f_open(&file, path, FA_READ) != FR_OK)
    {
        return 0;
    }
    const FSIZE_t size = f_size(&file);
    bool taken = size >= IMAGE_HEAD && size <= ISO_SIZE && read_at(&file, s_image_head, IMAGE_HEAD, 0);
    // Same first three letters but a different fourth: another region
    if (taken && memcmp(s_image_head, GAME_ID, ID_SIZE))
    {
        if (!memcmp(s_image_head, GAME_ID, 3))
        {
            problem(IMAGE_OTHER);
            memcpy(s_image_other, s_image_head, ID_SIZE);
        }
        taken = 0;
    }
    if (taken && !image_whole(&file, (u32)size))
    {
        problem(IMAGE_CUT);
        taken = 0;
    }
    if (taken && !image_retail(&file))
    {
        problem(IMAGE_CHANGED);
        taken = 0;
    }
    if (taken && !image_runs(&file))
    {
        problem(IMAGE_PIECES);
        taken = 0;
    }
    s_image_bytes = taken ? (u32)size : s_image_bytes;
    f_close(&file);
    return taken;
}

// Searches the folder at path and depth levels below it for an image of the game; path has room for PATH_SIZE
static bool image_search(char* const path, const int depth)
{
    DIR folder;
    FILINFO entry;
    u32 size = 0;
    while (path[size])
    {
        ++size;
    }
    if (f_opendir(&folder, path) != FR_OK)
    {
        return 0;
    }
    bool found = 0;
    while (!found && f_readdir(&folder, &entry) == FR_OK && entry.fname[0])
    {
        u32 name = 0;
        while (entry.fname[name])
        {
            ++name;
        }
        if (entry.fname[0] == '.' || entry.fattrib & (AM_HID | AM_SYS) || size + 1 + name >= PATH_SIZE)
        {
            continue;
        }
        path[size] = '/';
        memcpy(path + size + 1, entry.fname, name + 1);
        found = entry.fattrib & AM_DIR ? depth && image_search(path, depth - 1) : image_take(path);
        path[size] = 0;
    }
    f_closedir(&folder);
    return found;
}

// Mounts the open card's file system
static bool card_mount(void)
{
    const bool mounted = f_mount(&s_fs, "", 1) == FR_OK;
    s_found[s_storage - STORAGES] |= mounted ? FOUND_FAT : 0;
    return mounted;
}

// Whether the file at path on the card is this DOL: its payload header matches ours
static inline bool dol_here(const char* const path)
{
    static Payload head;
    FIL file;
    if (!card_mount() || f_open(&file, path, FA_READ) != FR_OK)
    {
        return 0;
    }
    const bool same = read_at(&file, &head, sizeof(head), DOL_TEXT + ((u32)&payload - (u32)_start)) &&
                      !memcmp(&head, &payload, sizeof(head));
    f_close(&file);
    return same;
}

// An image of the game anywhere on the card: in boot.dol's folder first, then from the root
static bool image_find(void)
{
    char path[PATH_SIZE];
    if (!card_mount())
    {
        return 0;
    }
    const u32 folder = own_path(path);
    path[folder ? folder - 1 : 0] = 0;
    if (image_search(path, 0))
    {
        return 1;
    }
    path[0] = 0;
    return image_search(path, IMAGE_DEPTH);
}
