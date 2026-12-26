// This DOL: its path on the card, and the game's payload at its end (code.payload), checked and applied.

#define ARENA_LOW ((volatile u32*)0x80000030)   // OSInit uses this instead of its own value if it isn't 0
#define EXI_PROBED ((u32*)0x800030C0)   // last probe time per slot, 0 after the IPL
#define CONSOLE_RETAIL_WII 0x23         // what Deluxe sets when the console type is 0 (a dev unit's value)
#define TV_MODE ((volatile u32*)0x800000CC)     // 0 NTSC, 1 PAL, 2 MPAL; VIConfigure halts if it doesn't match the game
#define SWISS_VARS ((u8*)0x800009B0)    // Swiss's disc, fragment list and EXI registers, which tell a game that Swiss
#define SWISS_VARS_SIZE 0x30            // reads its disc; cleared, since here it doesn't
#define APPLOADER 0x2440                // on the disc: date, then entry, size and trailer, then code
#define APPLOADER_CODE 0x20
#define APPLOADER_AT ((u8*)0x81200000)
#define GAME_START 0x80000000
#define GAME_END 0x81800000
#define PAYLOAD_MAGIC 0x474B504C        // GKPL
#define PAYLOAD_VERSION 2
#define CRC_POLYNOMIAL 0xEDB88320       // zlib's
#define ARGUMENTS_MAGIC 0x5F617267      // "_arg", which the Homebrew Channel and Swiss fill in
#define DOL_NAME "boot.dol"
#define DOL_TEXT 0x100                  // file offset of our one section, from dol() in __init__.py
#define DOL_HEAD 0x100                  // offsets, addresses and sizes of a DOL's 18 sections, then bss and entry
#define DOL_SECTIONS 18
#define RETAIL_PIECE 512                // most retail bytes payload_fits asks for at a time
#define PATH_SIZE 128

typedef struct
{
    u32 magic, version;
    u32 crc;                            // of the retail bytes the changes replace, in order
    u32 count;                          // number of changes, each an address, size and bytes
    u32 code, size;                     // code address and size; the code follows the changes
    void* handoff;                      // the game's IsoRuns, or 0
} Payload;

typedef void (*Report)(const char* format, ...);
typedef struct
{
    void (*init)(Report report);
    int (*next)(void** to, u32* size, u32* offset);     // 0 when the game is loaded
    void* (*close)(void);               // the game's entry
} Apploader;

typedef struct
{
    u32 magic;
    const char* line;                   // our path, then the arguments, each null-terminated
    u32 size;
} Arguments;

extern const Payload payload;           // loader.ld
extern const Arguments arguments;       // start.S
extern const u8 _start[];

// Our path on the card without the device (sd:/apps/game/boot.dol gives /apps/game/boot.dol) into path; returns the
// folder part's length. The Homebrew Channel and Swiss pass it, Dolphin and wiiload don't: then it's ISO_FOLDER and
// DOL_NAME.
static u32 own_path(char path[PATH_SIZE])
{
    const char* line = arguments.magic == ARGUMENTS_MAGIC && arguments.line ? arguments.line : 0;
    u32 size = 0, end = 0;
    for (u32 i = 0; line && i < arguments.size && line[i] && i < PATH_SIZE - 1; ++i)
    {
        if (line[i] == ':')
        {
            size = 0;
            end = 0;
            continue;
        }
        path[size++] = line[i];
        end = line[i] == '/' ? size : end;
    }
    if (!end)
    {
        memcpy(path, ISO_FOLDER, sizeof(ISO_FOLDER) - 1);
        end = sizeof(ISO_FOLDER) - 1;
        memcpy(path + end, DOL_NAME, sizeof(DOL_NAME));
        return end;
    }
    path[size] = 0;
    return end;
}

static u32 payload_crc(u32 crc, const u8* at, u32 size)
{
    crc = ~crc;
    while (size--)
    {
        crc ^= *at++;
        for (int bit = 0; bit < 8; ++bit)
        {
            crc = crc >> 1 ^ (CRC_POLYNOMIAL & -(crc & 1));
        }
    }
    return ~crc;
}

static const u32* next_change(const u32* const change)
{
    return change + 2 + change[1] / 4;
}

// Whether the retail bytes the payload replaces are the ones it was made from. bytes returns size bytes at a game
// address, at most RETAIL_PIECE at a time, or 0 if it can't.
static bool payload_fits(const u8* (*const bytes)(u32 address, u32 size))
{
    if (payload.magic != PAYLOAD_MAGIC || payload.version != PAYLOAD_VERSION)
    {
        return 0;
    }
    const u32* change = (const u32*)(&payload + 1);
    u32 crc = 0;
    for (u32 i = 0; i < payload.count; ++i, change = next_change(change))
    {
        for (u32 done = 0; done < change[1]; done += RETAIL_PIECE)
        {
            const u32 size = change[1] - done < RETAIL_PIECE ? change[1] - done : RETAIL_PIECE;
            const u8* const at = bytes(change[0] + done, size);
            if (!at)
            {
                return 0;
            }
            crc = payload_crc(crc, at, size);
        }
    }
    return crc == payload.crc;
}

static const u8* in_memory(const u32 address, const u32 size)
{
    (void)size;
    return (const u8*)address;
}

// False, with nothing changed, if the retail bytes don't match the ones the payload was made from
static bool payload_apply(void)
{
    if (!payload_fits(in_memory))
    {
        return 0;
    }
    const u32* change = (const u32*)(&payload + 1);
    for (u32 i = 0; i < payload.count; ++i, change = next_change(change))
    {
        memcpy((void*)change[0], change + 2, change[1]);
        flush((void*)change[0], change[1]);
    }
    memcpy((void*)payload.code, change, payload.size);
    flush((void*)payload.code, payload.size);
    return 1;
}
