// The hooks, game classes as structs, and basics such as bool, offsetof, COUNT, STATE and the SDK's pads.

#ifndef GECKOKIT_H
#define GECKOKIT_H

// Each hook goes on its own line above the function it jumps to and expands to nothing; geckokit.code reads and
// applies them. A BRANCH_HOOK's function jumps back to <to>_return. An ENTRY_HOOK's original stays callable through a
// thunk in hooks.h. CODE_HOOK is a CodeWord table entry, the only hook that's indented.
#define CALL_HOOK(address, original, to)        // the bl at address calls to instead of original, a game function
#define ENTRY_HOOK(address, instruction, original, to)  // the entry of original branches to to, which may call it
#define VTABLE_HOOK(address, original, to)      // the slot of a vtable at address, which holds original, gets to
#define BRANCH_HOOK(address, instruction, to)   // a branch to to at address, where the game has instruction
#define LINK_HOOK(address, instruction, to)     // as BRANCH_HOOK, with a bl
#define WORD_HOOK(address, instruction, word)   // the word at address, instruction in the retail game, becomes word
#define CODE_HOOK(address, instruction) {(unsigned int*)(address), (instruction)}

// A game word our code changes at run time, with the retail value to put back
typedef struct
{
    unsigned int* word;
    unsigned int retail;
} CodeWord;

#define bool char
#define offsetof(type, field) __builtin_offsetof(type, field)
#define COUNT(array) ((int)(sizeof(array) / sizeof((array)[0])))
// For two tables that go together, such as names and their values
#define SAME_COUNT(names, values) _Static_assert(COUNT(names) == COUNT(values), #values " doesn't fit " #names)

// Our section has no .bss, and variables there would end up in the heap
#ifdef __PPC__
#define STATE __attribute__((section(".data")))
#else
#define STATE
#endif

// A game class is a union of the fields we use, each at its offset. SIZE must be a multiple of 4, or the union rounds
// it up and an array's stride is wrong. On the host (clangd, unit tests) pointers are 8 bytes, so offsets are doubled.
#ifdef __PPC__
#define AT(offset) (offset)
#else
#define AT(offset) (2 * (offset))
#endif
#define GLUE(a, b) a##b
#define LINE_NAME(name, line) GLUE(name, line)
#define FIELD(offset, type, name) struct { char LINE_NAME(at_, __LINE__)[AT(offset)]; type name; \
    _Static_assert(AT(offset) % _Alignof(type) == 0, #name " isn't aligned for its type"); }
#define SIZE(size) FIELD(size, char, end[0]); _Static_assert((size) % 4 == 0, "a class of this size can't be an array")

// The SDK's pads: a port's PADStatus and its button masks
typedef struct {
    unsigned short buttons;
    signed char stick_x, stick_y;       // -128 to 127, up is positive
    signed char substick_x, substick_y;
    unsigned char trigger_l, trigger_r, analog_a, analog_b;
    signed char error;
} PADStatus;
#define PAD_LEFT 0x0001
#define PAD_RIGHT 0x0002
#define PAD_DOWN 0x0004
#define PAD_UP 0x0008
#define PAD_Z 0x0010
#define PAD_R 0x0020
#define PAD_L 0x0040
#define PAD_A 0x0100
#define PAD_B 0x0200
#define PAD_X 0x0400
#define PAD_Y 0x0800
#define PAD_START 0x1000
#define PAD_DIRECTIONS (PAD_LEFT | PAD_RIGHT | PAD_DOWN | PAD_UP)

// The time base register, for a seed that differs every boot (0 on the host)
static inline unsigned time_base(void) {
    unsigned ticks = 0;
#ifdef __PPC__
    __asm__ volatile("mftb %0" : "=r"(ticks));
#endif
    return ticks;
}

#endif
