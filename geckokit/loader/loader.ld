/* Where Deluxe puts its DOL: above the game and its payload, below the screen memory (LOADER_END in __init__.py), the
   apploader and the Homebrew Channel's limit. The stack is below it. */
ENTRY(_start)
SECTIONS
{
    /DISCARD/ : { *(.eh_frame) *(.comment) *(.gnu.attributes) }
    . = 0x80900000;
    .text : { *(.text.start) *(.text*) }
    .rodata : { *(.rodata*) }
    .data : { *(.data*) *(.sdata*) }
    .bss : { *(.bss*) *(.sbss*) *(COMMON) }
    . = ALIGN(32);
    payload = .;
}
