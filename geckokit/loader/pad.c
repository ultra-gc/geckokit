// The controllers in ports 1 to 4, read one at a time over SI as the SDK's __SITransfer does, with nothing left
// running for the game's SIInit. Included by the program.

#define SI_WII ((volatile u32*)0xCD006400)  // SI at its Wii address, for when the old addresses aren't open
#define SI_CONTROL (0x34 / 4)           // COMCSR
#define SI_STATUS (0x38 / 4)            // four error bits per port, port 1 highest, cleared by writing them
#define SI_BUFFER (0x80 / 4)            // what goes out, then what came back
#define SI_DONE 0x80000000              // TCINT, cleared by writing it
#define SI_NO_ANSWER 0x20000000         // COMERR
#define SI_START 1
#define SI_PORTS 4
#define PAD_ASK 0x40030000              // buttons and sticks, analog mode 3, no rumble; three bytes
#define PAD_ANSWER 8
#define PAD_WAIT 2                      // milliseconds
#define PAD_ERROR 0x80000000            // in the answer
#define PAD_ORIGIN 0x80                 // set in every answer's buttons
#define PAD_STICK 48                    // how far from the middle the stick counts as the D-pad

// The SDK's PAD_BUTTON_ values
#define PAD_LEFT 0x0001
#define PAD_RIGHT 0x0002
#define PAD_DOWN 0x0004
#define PAD_UP 0x0008
#define PAD_Z 0x0010
#define PAD_A 0x0100
#define PAD_B 0x0200
#define PAD_X 0x0400
#define PAD_Y 0x0800
#define PAD_START 0x1000

static volatile u32* s_si = (volatile u32*)0xCC006400;
#define SI s_si

static bool si_wait(void)
{
    for (const u32 start = time_base(); SI[SI_CONTROL] & SI_START;)
    {
        if (time_base() - start > ticks_of(PAD_WAIT))
        {
            return 0;
        }
    }
    return 1;
}

static u32 pad_read(const int port)
{
    if (!si_wait())
    {
        return 0;
    }
    SI[SI_STATUS] = 0x0F000000 >> (8 * port);
    SI[SI_BUFFER] = PAD_ASK;
    SI[SI_CONTROL] = SI_DONE | 3 << 16 | PAD_ANSWER << 8 | port << 1 | SI_START;
    if (!si_wait())
    {
        return 0;
    }
    const u32 control = SI[SI_CONTROL], answer = SI[SI_BUFFER];
    SI[SI_CONTROL] = SI_DONE;
    if (control & SI_NO_ANSWER || answer & PAD_ERROR)
    {
        return 0;
    }
    const int x = (int)(answer >> 8 & 0xFF) - 0x80, y = (int)(answer & 0xFF) - 0x80;
    return (answer >> 16 & ~PAD_ORIGIN) | (y > PAD_STICK ? PAD_UP : 0) | (y < -PAD_STICK ? PAD_DOWN : 0) |
           (x > PAD_STICK ? PAD_RIGHT : 0) | (x < -PAD_STICK ? PAD_LEFT : 0);
}

// The buttons held on any controller
static u32 pad_buttons(void)
{
    u32 buttons = 0;
    for (int port = 0; port < SI_PORTS; ++port)
    {
        buttons |= pad_read(port);
    }
    return buttons;
}
