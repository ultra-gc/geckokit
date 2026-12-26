// Wii mode setup (Homebrew Channel with <ahb_access/>, or Dolphin): GameCube registers back at their old addresses,
// drive reset through the GPIOs, and MEM2 mapped for the game's ARAM. Included by the program.

#include "wii.h"                        // geckokit/code: wii_mode(), stub_leave()

#define HOLLYWOOD ((volatile u32*)0xCD800000)   // in words
#define ARM_IRQ_MASK (0x3C / 4)
#define ARM_DI 0x40000                  // drive interrupt, which the game handles
#define AHB_PROT (0x64 / 4)
#define AHB_OPEN 0xFFFFFFFF
#define AIP_PROT (0x70 / 4)
#define AIP_OLD 1                       // clear: DI, SI, EXI and AI at 0xCC00xxxx
#define GPIO_OUT (0xE0 / 4)
#define GPIO_DRIVE 0x10                 // the drive's spin-up held off
#define RESETS (0x194 / 4)
#define RESET_DRIVE 0x400               // clear: the drive in reset
#define AI_CONTROL (*(volatile u32*)0xCC006C00)
#define WII_BUS 243000000
#define HID4_MORE_BATS 0x02000000       // BAT4 to BAT7, which the game's OSInit doesn't touch
#define MEM2_BAT_UPPER 0x900007FF       // 64 MB at 0x90000000, for supervisor and user
#define MEM2_BAT_LOWER 0x10000002       // from 0x10000000, cached, read and write

// Whether the Homebrew Channel gave us hardware access (<ahb_access/> in the meta.xml next to the DOL)
static bool wii_open(void)
{
    return HOLLYWOOD[AHB_PROT] == AHB_OPEN;
}

static void wii_start(void)
{
    HOLLYWOOD[AIP_PROT] &= ~AIP_OLD;
    HOLLYWOOD[ARM_IRQ_MASK] &= ~ARM_DI;
    BUS_CLOCK = WII_BUS;
    // Dolphin starts a DOL with an mtspr to HID4 in Wii mode, so GameCube mode test builds leave it out
#ifndef GAMECUBE_ONLY
    u32 hid4;
    __asm__ volatile("mfspr %0,1011" : "=r"(hid4));
    __asm__ volatile("mtspr 1011,%0; isync" : : "r"(hid4 | HID4_MORE_BATS));
#endif
    __asm__ volatile("mtspr 568,%0; mtspr 569,%1; isync" : : "r"(0), "r"(MEM2_BAT_LOWER));     // DBAT4
    __asm__ volatile("mtspr 568,%0; isync" : : "r"(MEM2_BAT_UPPER));
}

static void wii_drive_reset(void)
{
    HOLLYWOOD[GPIO_OUT] &= ~GPIO_DRIVE;
    HOLLYWOOD[RESETS] &= ~RESET_DRIVE;
    wait(RESET_HOLD);
    HOLLYWOOD[RESETS] |= RESET_DRIVE;
}
