// The drive through its registers: commands, disc reads, and whether it has a disc.

#define DI ((volatile u32*)0xCC006000)
#define DI_STATUS 0
#define DI_COMMAND 2                    // three words
#define DI_MEMORY 5
#define DI_LENGTH 6
#define DI_CONTROL 7
#define DI_ANSWER 8                     // an immediate command's answer
#define DI_CLEAR 0x54                   // clears the break, done and error flags, leaves their interrupts off
#define DI_ERROR 0x04
#define DI_DONE 0x10
#define DI_READ 0xA8000000
#define DI_READ_ID 0xA8000040           // the first read after the disc goes in, its first 32 bytes
#define DI_REQUEST_ERROR 0xE0000000     // the last error; the answer's top byte says what the drive is doing
#define DI_COVER_OPEN 1
#define DI_NO_DISC 3
#define DI_START 3                      // DMA in and go
#define DI_SEND 7                       // DMA out and go
#define DI_IMMEDIATE 1                  // go, no DMA
#define PI_RESET ((volatile u32*)0xCC003024)
#define PI_DRIVE 4                      // drive bit: cleared holds the drive in reset
#define RESET_HOLD 1                    // milliseconds to hold the reset, well over the SDK's 12 microseconds
#define RESET_WAIT 1150                 // milliseconds before the drive takes a command, as the SDK waits
#define ID_TRIES 75                     // reads of the disc ID, RETRY_WAIT apart, while the drive spins up: 15 s
#define RETRY_WAIT 200
#define COMMAND_WAIT 10000              // milliseconds a read may take, seeks and spin-up included
#define DISC_ID ((u8*)0x80000000)       // the disc's first 32 bytes, as the IPL leaves them
#define ID_SIZE 6                       // game code and maker code

// A drive command of three words. With to, length bytes come in by DMA, or go out with out (to 32-byte aligned,
// length a multiple of 32); without, the answer is in DI_ANSWER. False on an error or after wait_ms.
static bool drive_transfer(const u32 command, const u32 first, const u32 second, void* const to, const u32 length,
                           const bool out, const u32 wait_ms)
{
    if (to)
    {
        flush(to, length);
    }
    DI[DI_STATUS] = DI_CLEAR;
    DI[DI_COMMAND] = command;
    DI[DI_COMMAND + 1] = first;
    DI[DI_COMMAND + 2] = second;
    DI[DI_MEMORY] = (u32)to & 0x1FFFFFFF;
    DI[DI_LENGTH] = length;
    DI[DI_ANSWER] = 0;
    DI[DI_CONTROL] = !to ? DI_IMMEDIATE : out ? DI_SEND : DI_START;
    for (const u32 start = time_base(); DI[DI_CONTROL] & 1;)
    {
        if (time_base() - start > ticks_of(wait_ms))
        {
            return 0;
        }
    }
    return to ? (DI[DI_STATUS] & (DI_DONE | DI_ERROR)) == DI_DONE : !(DI[DI_STATUS] & DI_ERROR);
}

static bool drive_command(const u32 command, const u32 first, const u32 second, void* const to, const u32 length,
                          const u32 wait_ms)
{
    return drive_transfer(command, first, second, to, length, 0, wait_ms);
}

// to must be 32-byte aligned; size is rounded up to 32 for the drive's DMA, which apploader reads expect
static bool disc_command(const u32 command, void* const to, const u32 size, const u32 offset)
{
    const u32 length = (size + 31) & ~31;
    return drive_command(command, offset >> 2, length, to, length, COMMAND_WAIT);
}

// Whether the drive's cover is open or it has no disc, asked as Deluxe does
static bool drive_empty(void)
{
    const u32 state = drive_command(DI_REQUEST_ERROR, 0, 0, 0, 0, RETRY_WAIT) ? DI[DI_ANSWER] >> 24 : 0;
    return state == DI_COVER_OPEN || state == DI_NO_DISC;
}
