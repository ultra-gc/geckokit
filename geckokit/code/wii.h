// Wii mode detection and the Homebrew Channel's or Swiss's return stub, for boot.dol and game code

#ifndef GECKOKIT_WII_H
#define GECKOKIT_WII_H

#define CONSOLE_TYPE (*(volatile unsigned int*)0x8000002C)  // under 8 (masked) on a GameCube, 0 or 8 and up on a Wii
#define BROADWAY 0x7000                 // Wii CPU in the PVR (0x00087102); Gekko is 0x00083214
#define ESPRESSO 0x7001                 // Wii U CPU in the PVR's high half (0x70010201), in vWii
#define STUB 0x80001800                 // the Homebrew Channel or Swiss return stub, STUBHAXX after its first word
#define STUB_MAGIC 0x53545542
#define STUB_MAGIC_2 0x48415858

static inline _Bool wii_mode(void)
{
    unsigned int version;
    __asm__ volatile("mfpvr %0" : "=r"(version));
    // A Wii in GameCube mode still reports Broadway, but with a GameCube console type
    return ((version & 0xF000) == BROADWAY || version >> 16 == ESPRESSO) &&
           (CONSOLE_TYPE == 0 || (CONSOLE_TYPE & 0x0FFFFFFF) >= 8);
}

// The Homebrew Channel's stub, or Swiss's on a GameCube
static inline _Bool stub_there(void)
{
    const unsigned int* const stub = (const unsigned int*)STUB;
    return stub[1] == STUB_MAGIC && stub[2] == STUB_MAGIC_2;
}

// Returns to the Homebrew Channel or Swiss if its stub is there, else does nothing
static inline void stub_leave(void)
{
    if (stub_there())
    {
        ((void (*)(void))STUB)();
    }
}

#endif
