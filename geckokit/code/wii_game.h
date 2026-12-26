// Wii mode for a GameCube game that boot.dol started from the Homebrew Channel: the game's ARAM is MEM2 (mapped at
// 0x90000000 by boot.dol), which the DSP reads at the same addresses; the drive takes physical addresses; and the way
// back is the Homebrew Channel's stub or a restart through IOS. The game's hooks call these. Include it after sdio.h,
// usb.h and the game's declarations of DCFlushRange and DCInvalidateRange.

#ifndef GECKOKIT_WII_GAME_H
#define GECKOKIT_WII_GAME_H

#include "wii.h"

#define ARAM_MEM2 0x10000000            // ARAM addresses in Wii mode are MEM2's own
#define ARAM_SIZE 0x1000000             // as on a GameCube, so the game's heaps come out the same
#define ARAM_SYSTEM 0x4000              // reserved by the SDK, including the memory card unlock
#define CARD_TASK_WORK 0x50             // workArea in a memory card's DSPTaskInfo (at 0x30 in its CARDControl)
#define CARD_PARAM_ARAM 8               // aramAddr in the unlock's CARDDecParam, at the card's workArea
#define STM_HOT_RESET 0x2001            // ioctl on /dev/stm/immediate, how libogc restarts a Wii

// The CPU address of an ARAM address: MEM2 for ours, main memory for the rest, as the SDK's DMA takes them
static inline void* aram_place(const unsigned int address)
{
    if ((address & 0xF0000000) == ARAM_MEM2)
    {
        return (void*)(0x90000000 | (address & 0x0FFFFFFF));
    }
    return (void*)(0x80000000 | (address & 0x01FFFFFF));
}

// An ARAM transfer done by the CPU before it returns. The copy is flushed, since the DSP reads it from MEM2 and a game
// may invalidate main memory after a transfer; a MEM2 source is read fresh in case the DSP wrote to it.
static inline void aram_copy(const unsigned int source, const unsigned int dest, const unsigned int length)
{
    void* const from = aram_place(source);
    void* const to = aram_place(dest);
    if ((source & 0xF0000000) == ARAM_MEM2)
    {
        DCInvalidateRange(from, length);
    }
    __builtin_memcpy(to, from, length);
    DCFlushRange(to, length);
}

// The memory card unlock's DSP code keeps its data at ARAM 0, which in Wii mode is the start of main memory, so this
// points it at MEM2. Call it from the SDK's InitCallback with the card's DSP task, before the task gets its data.
static inline void aram_card_unlock(void* const task)
{
    unsigned int* const work = *(unsigned int**)((char*)task + CARD_TASK_WORK);
    work[CARD_PARAM_ARAM / 4] = ARAM_MEM2;
    DCFlushRange(work, 16);
}

// In Wii mode the drive needs a physical DMA address, but the SDK passes a cached one; a GameCube drops the top bits
// itself
static inline void* dvd_physical(void* const at)
{
    return wii_mode() ? (void*)ios_physical(at) : at;
}

// Back to the Homebrew Channel through its stub, or else a restart through IOS. Call it with no IOS request in
// flight; interrupts are only off for the stub, as IOS's answers need them.
static inline void wii_leave(void)
{
    static const char path[] __attribute__((aligned(32))) = "/dev/stm/immediate";
    static unsigned int in[8] __attribute__((aligned(32))) STATE, out[8] __attribute__((aligned(32))) STATE;
    sdio_close();
    usb_close();
    const unsigned int msr = ios_interrupts_off();
    stub_leave();
    ios_interrupts_back(msr);
    ios_start();                        // in case no card was opened
    const int fd = ios_open(path);
    if (fd >= 0)
    {
        ios_ioctl(fd, STM_HOT_RESET, in, sizeof(in), out, sizeof(out));
    }
}

#endif
