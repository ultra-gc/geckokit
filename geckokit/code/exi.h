// An EXI channel shared with the SDK, for a card on SPI (spi_sd.h's SPI_SD_LOCK): the calling thread sleeps while the
// SDK holds the channel, and the SDK's unlock wakes it. Include it after the game's declarations of EXILock,
// EXIUnlock, OSDisableInterrupts, OSRestoreInterrupts, OSSleepThread, OSWakeupThread and OSThreadQueue.

#ifndef GECKOKIT_EXI_H
#define GECKOKIT_EXI_H

static OSThreadQueue s_exi_waiting STATE;  // zeroed is empty, as OSInitThreadQueue leaves it

static __attribute__((unused)) void exi_unlocked(const int channel, void* const context)
{
    (void)channel;
    (void)context;
    OSWakeupThread(&s_exi_waiting);
}

// Locks the channel for that device, sleeping while the SDK holds it
static __attribute__((unused)) void exi_take(const int channel, const int device)
{
    const int interrupts = OSDisableInterrupts();
    while (!EXILock(channel, device, exi_unlocked))
    {
        OSSleepThread(&s_exi_waiting);
    }
    OSRestoreInterrupts(interrupts);
}

static __attribute__((unused)) void exi_give(const int channel)
{
    EXIUnlock(channel);
}

#endif
