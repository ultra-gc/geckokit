/* boot.dol's entry: interrupts off and a stack below the DOL, then the program's boot() */
    .section .text.start
    .globl _start, arguments
_start:
    b 1f
    .ascii "_arg"               /* the Homebrew Channel and Swiss put our path here, as libogc's crt0 expects */
arguments:
    .long 0, 0, 0, 0, 0, 0      /* magic, command line, its size, argc, argv, end */
1:
    mfmsr 3
    rlwinm 3,3,0,17,15          /* EE off */
    mtmsr 3
    isync
    lis 1,_start@h
    ori 1,1,_start@l
    li 0,0
    stwu 0,-16(1)
    b boot
#ifndef GAMECUBE_ONLY
    mtspr 1011,3                /* never runs; Dolphin starts a DOL with an mtspr to HID4 in Wii mode */
#endif
