// Helpers for a program's menu: the pads read every tick with the buttons pressed since the last one, a cursor they
// move, RESET, and a regular check whether a disc or a USB drive went in.

#define MENU_TICK 16                    // milliseconds between two reads of the pads
#define MENU_LOOK_EVERY 500             // milliseconds between two checks of the drive, as in Deluxe
#define PI_CAUSE ((volatile u32*)0xCC003000)
#define PI_RESET_UP 0x10000             // set while RESET isn't pressed

typedef struct
{
    u32 held, pressed;                  // the buttons at the last tick, and the ones that went down at it
    u32 tick;
    bool reset;                         // RESET down at the last tick
    bool empty;                         // the drive had no disc at the last look
} Menu;

// The buttons held now don't count as pressed. drive: watch the drive for a disc going in.
static void menu_start(Menu* const menu, const bool drive)
{
    *menu = (Menu){pad_buttons(), 0, 0, 0, drive && drive_empty()};
}

// Waits a tick and reads the pads
static void menu_tick(Menu* const menu)
{
    wait(MENU_TICK);
    ++menu->tick;
    const u32 buttons = pad_buttons();
    menu->pressed = buttons & ~menu->held;
    menu->held = buttons;
}

// Whether RESET was let go since the last tick; only on a GameCube, as a Wii reports it to IOS
static bool menu_reset(Menu* const menu)
{
    const bool down = !(*PI_CAUSE & PI_RESET_UP);
    const bool released = menu->reset && !down;
    menu->reset = down;
    return released;
}

// The row after up or down was pressed, from 0 to last
static int menu_row(const Menu* const menu, const int row, const int last)
{
    return menu->pressed & PAD_UP && row > 0 ? row - 1 : menu->pressed & PAD_DOWN && row < last ? row + 1 : row;
}

// Every MENU_LOOK_EVERY: whether a disc went into the drive (with drive), or in Wii mode a USB drive came or went
static bool menu_game_in(Menu* const menu, const bool drive)
{
    if (menu->tick % (MENU_LOOK_EVERY / MENU_TICK))
    {
        return 0;
    }
    const bool now = drive && drive_empty();
    const bool in = (menu->empty && !now) || (s_wii && usb_changed());
    menu->empty = now;
    return in;
}
