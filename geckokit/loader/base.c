// Types, memcpy and memset, time and the caches, for every part of a boot.dol program. Included first.

typedef unsigned char u8;
typedef unsigned short u16;
typedef unsigned int u32;
typedef _Bool bool;

#define BUS_CLOCK (*(volatile u32*)0x800000F8)  // the time base runs at a quarter of it
#define GAMECUBE_BUS 162000000          // if BUS_CLOCK is 0

static bool s_wii;                      // running in Wii mode

// gcc emits calls to these even with -ffreestanding
void* memcpy(void* const to, const void* const from, u32 size)
{
    u8* a = to;
    const u8* b = from;
    while (size--)
    {
        *a++ = *b++;
    }
    return to;
}

void* memset(void* const to, const int value, u32 size)
{
    u8* a = to;
    while (size--)
    {
        *a++ = value;
    }
    return to;
}

static u32 ticks_of(const u32 milliseconds)
{
    return (BUS_CLOCK ? BUS_CLOCK : GAMECUBE_BUS) / 4000 * milliseconds;
}

static u32 time_base(void)
{
    u32 ticks;
    __asm__ volatile("mftb %0" : "=r"(ticks));
    return ticks;
}

static void wait(const u32 milliseconds)
{
    for (const u32 start = time_base(); time_base() - start < ticks_of(milliseconds);)
    {
    }
}

// Flushes the data cache, before a DMA or before running code
static void flush(const void* const at, const u32 size)
{
    for (u32 line = (u32)at & ~31; line < (u32)at + size; line += 32)
    {
        __asm__ volatile("dcbf 0,%0" : : "r"(line) : "memory");
    }
    __asm__ volatile("sync" : : : "memory");
}

static void forget_code(const u32 start, const u32 end)
{
    for (u32 line = start & ~31; line < end; line += 32)
    {
        __asm__ volatile("icbi 0,%0" : : "r"(line) : "memory");
    }
    __asm__ volatile("sync; isync" : : : "memory");
}
