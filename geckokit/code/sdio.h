// The Wii's SD slot through IOS (/dev/sdio/slot0, ios.h) in 512-byte sectors, for boot.dol and game code in Wii mode.
// IOS initializes the card; this only selects it, sets 4-bit mode and the block size, and reads and writes.

#ifndef GECKOKIT_SDIO_H
#define GECKOKIT_SDIO_H

#include "ios.h"

#define SDIO_SECTOR 512
#define SDIO_MOST 64                    // max sectors per command
#define SDIO_OPEN_WAIT 2                // seconds to wait for IOS to have the slot ready
#define SDIO_WRITE_REGISTER 1
#define SDIO_READ_REGISTER 2
#define SDIO_RESET 4                    // returns the card's address in the high half
#define SDIO_CLOCK 6
#define SDIO_COMMAND 7
#define SDIO_STATUS 0x0B
#define SDIO_THERE 0x1                  // in the status
#define SDIO_SDHC 0x100000              // addressed by sector, not by byte
#define SDIO_HOST_CONTROL 0x28          // host register
#define SDIO_4_BITS 0x02                // bit in SDIO_HOST_CONTROL
#define SDIO_AC 3                       // command type for all of these, as libogc and Deluxe use
#define SDIO_R1 1                       // response type
#define SDIO_R1B 2
#define SD_SELECT 7
#define SD_BLOCK_SIZE 16
#define SD_READ_BLOCKS 18
#define SD_WRITE_BLOCKS 25
#define SD_APP 55                       // next command is an app command
#define SD_BUS_WIDTH 6                  // app command: 2 for 4 bits

// Sent at their exact size, stored 32-byte aligned
typedef struct
{
    unsigned int command, type, answer, argument, blocks, block_size, buffer, dma, unused;
} SdioCommand;
#define SDIO_COMMAND_SIZE 0x24

typedef struct
{
    unsigned int at, unused[2], size, value, unused_2;
} SdioRegister;
#define SDIO_REGISTER_SIZE 0x18

static int s_sdio_fd STATE = -1;
static unsigned int s_sdio_card STATE;  // card address, in the high half
static _Bool s_sdio_sdhc STATE;
#define SDIO_ANSWER 16                  // command response size; other ioctls return 4 bytes or nothing
static unsigned int s_sdio_answer[8] __attribute__((aligned(32))) STATE;   // own cache line, IOS writes it

// Uses libogc's response size for each, since IOS may reject others
static inline int sdio_ioctl(const unsigned int command, const void* const in, const unsigned int size,
                             const unsigned int answer)
{
    return ios_ioctl(s_sdio_fd, command, in, size, answer ? s_sdio_answer : 0, answer);
}

// ioctlv without data on SDHC, ioctl otherwise, like libogc and Deluxe
static inline _Bool sdio_command(const unsigned int command, const unsigned int type, const unsigned int answer,
                                 const unsigned int argument)
{
    static SdioCommand sent __attribute__((aligned(32))) STATE;
    static IosVector vectors[3] __attribute__((aligned(32))) STATE;
    sent = (SdioCommand){command, type, answer, argument, 0, 0, 0, 0, 0};
    if (!s_sdio_sdhc)
    {
        return sdio_ioctl(SDIO_COMMAND, &sent, SDIO_COMMAND_SIZE, SDIO_ANSWER) >= 0;
    }
    vectors[0] = (IosVector){ios_physical(&sent), SDIO_COMMAND_SIZE};
    vectors[1] = (IosVector){0, 0};
    vectors[2] = (IosVector){ios_physical(s_sdio_answer), SDIO_ANSWER};
    ios_flush(&sent, SDIO_COMMAND_SIZE);
    ios_flush(s_sdio_answer, SDIO_ANSWER);
    const int result = ios_ioctlv(s_sdio_fd, SDIO_COMMAND, 2, 1, vectors);
    ios_flush(s_sdio_answer, SDIO_ANSWER);
    return result >= 0;
}

static inline _Bool sdio_select(const _Bool card)
{
    return sdio_command(SD_SELECT, SDIO_AC, SDIO_R1B, card ? s_sdio_card : 0);
}

// Selects the card, sets it up and deselects it
static inline _Bool sdio_setup(void)
{
    static SdioRegister reg __attribute__((aligned(32))) STATE;
    static unsigned int clock __attribute__((aligned(32))) STATE;
    reg = (SdioRegister){SDIO_HOST_CONTROL, {0}, 1, 0, 0};
    if (sdio_ioctl(SDIO_READ_REGISTER, &reg, SDIO_REGISTER_SIZE, 4) < 0)
    {
        return 0;
    }
    reg.value = s_sdio_answer[0] | SDIO_4_BITS;
    clock = 1;
    if (sdio_ioctl(SDIO_WRITE_REGISTER, &reg, SDIO_REGISTER_SIZE, 0) < 0 || sdio_ioctl(SDIO_CLOCK, &clock, 4, 0) < 0 ||
        !sdio_select(1))
    {
        return 0;
    }
    const _Bool set = sdio_command(SD_BLOCK_SIZE, SDIO_AC, SDIO_R1, SDIO_SECTOR) &&
                      sdio_command(SD_APP, SDIO_AC, SDIO_R1, s_sdio_card) &&
                      sdio_command(SD_BUS_WIDTH, SDIO_AC, SDIO_R1, 2);
    return sdio_select(0) && set;
}

// False without a card in the slot; the next call tries again
static inline _Bool sdio_open(void)
{
    static const char path[] __attribute__((aligned(32))) = "/dev/sdio/slot0";
    if (s_sdio_fd >= 0)
    {
        return 1;
    }
    ios_start();
    int fd = ios_open(path);
    // IOS may not have the slot ready yet, so retry every 100 ms for a while, like Deluxe
    for (const unsigned int start = ios_ticks();
         fd == IOS_NO_DEVICE && ios_ticks() - start < IOS_BUS_CLOCK / 4 * SDIO_OPEN_WAIT;)
    {
        ios_pause(100);
        fd = ios_open(path);
    }
    if (fd < 0)
    {
        return 0;
    }
    s_sdio_fd = fd;
    _Bool there = sdio_ioctl(SDIO_RESET, 0, 0, 4) >= 0;
    s_sdio_card = s_sdio_answer[0] & 0xFFFF0000;
    there = there && sdio_ioctl(SDIO_STATUS, 0, 0, 4) >= 0 && (s_sdio_answer[0] & SDIO_THERE);
    s_sdio_sdhc = (s_sdio_answer[0] & SDIO_SDHC) != 0;
    if (!there || !sdio_setup())
    {
        ios_close(fd);
        s_sdio_fd = -1;
        return 0;
    }
    return 1;
}

// Closes the slot so the next program can open it
static inline void sdio_close(void)
{
    if (s_sdio_fd >= 0)
    {
        ios_close(s_sdio_fd);
        s_sdio_fd = -1;
    }
}

// Reads or writes count sectors at at (32-byte aligned, MEM1 or MEM2) with SD_READ_BLOCKS or SD_WRITE_BLOCKS
static inline _Bool sdio_blocks(const unsigned int command, unsigned int sector, unsigned int count, unsigned char* at)
{
    static SdioCommand sent __attribute__((aligned(32))) STATE;
    static IosVector vectors[3] __attribute__((aligned(32))) STATE;
    if (!sdio_select(1))
    {
        return 0;
    }
    _Bool done = 1;
    while (done && count)
    {
        const unsigned int now = count < SDIO_MOST ? count : SDIO_MOST;
        sent = (SdioCommand){command, SDIO_AC, SDIO_R1, s_sdio_sdhc ? sector : sector * SDIO_SECTOR, now,
                             SDIO_SECTOR, ios_physical(at) | 0x80000000, 1, 0};
        vectors[0] = (IosVector){ios_physical(&sent), SDIO_COMMAND_SIZE};
        vectors[1] = (IosVector){ios_physical(at), now * SDIO_SECTOR};
        vectors[2] = (IosVector){ios_physical(s_sdio_answer), SDIO_ANSWER};
        ios_flush(&sent, SDIO_COMMAND_SIZE);
        ios_flush(at, now * SDIO_SECTOR);
        done = ios_ioctlv(s_sdio_fd, SDIO_COMMAND, 2, 1, vectors) >= 0;
        ios_flush(at, now * SDIO_SECTOR);
        sector += now;
        count -= now;
        at += now * SDIO_SECTOR;
    }
    return sdio_select(0) && done;
}

static inline _Bool sdio_read(const unsigned int sector, const unsigned int count, unsigned char* const to)
{
    return sdio_blocks(SD_READ_BLOCKS, sector, count, to);
}

static inline _Bool sdio_write(const unsigned int sector, const unsigned int count, const unsigned char* const from)
{
    return sdio_blocks(SD_WRITE_BLOCKS, sector, count, (unsigned char*)from);
}

#endif
