// Video: 480p or 480i set up from the SDK's timing, a canvas copied onto the XFB, and the picture off for the game.
// Dolphin starts a DOL with the picture off and Swiss may have left 480p on.

#define VI ((volatile u16*)0xCC002000)  // indexed in halfwords, like the SDK
#define VI_VERTICAL 0
#define VI_DISPLAY 1                    // bit 0 on, bit 1 reset, bit 2 progressive, bits 8 and 9 the format (NTSC 0)
#define VI_HORIZONTAL 2                 // two words, high half first
#define VI_ODD 6                        // odd field lines after and before the picture
#define VI_EVEN 8
#define VI_BURST 10                     // two words
#define VI_TOP 14                       // framebuffer per field
#define VI_BOTTOM 18
#define VI_PICTURE 36                   // stride and width, in units of 32 bytes
#define VI_SCALING 37
#define VI_CLOCK 54                     // 0: 27 MHz for interlaced, 1: 54 MHz for progressive
#define VI_DTV 55                       // bit 0: a component or digital cable is in
#define XFB_AT 0xC00000                 // unused before the game starts, below 16 MB for the VI
#define XFB ((u32*)(0x80000000 | XFB_AT))
#define XFB_WIDTH 672                   // near the game's 666, which the VI stretches from 608
#define XFB_HEIGHT 480
#define XFB_LINE (XFB_WIDTH * 2)        // bytes, YCbCr 4:2:2
#define CANVAS ((u32*)0x80D00000)       // a YCbCr color per pixel, between the XFB and the apploader

static bool s_video;

// 672x480 from the SDK's NTSC timing
static const u16 VIDEO[][2] = {
    {VI_HORIZONTAL, 0x4769},            // sync start 71, end 105
    {VI_HORIZONTAL + 1, 429},           // half a line
    {VI_HORIZONTAL + 2, 0x030A},        // picture from 146 to 389
    {VI_HORIZONTAL + 3, 0x4940},
    {VI_SCALING, 0x100},                // none
    {VI_TOP, XFB_AT >> 16}, {VI_TOP + 1, XFB_AT & 0xFFFF},
};

// Interlaced; a PAL console shows it as PAL60
static const u16 INTERLACED[][2] = {
    {VI_VERTICAL, 6 | 240 << 4},        // equalization, then 240 lines a field
    {VI_ODD, 3}, {VI_ODD + 1, 24},
    {VI_EVEN, 2}, {VI_EVEN + 1, 25},
    {VI_BURST, 0x410C}, {VI_BURST + 1, 0x410C},
    {VI_BURST + 2, 0x40ED}, {VI_BURST + 3, 0x40ED},
    {VI_PICTURE, 42 << 8 | 84},         // 672 pixel lines, fields on alternate lines
    {VI_CLOCK, 0},
    {VI_BOTTOM, (XFB_AT + XFB_LINE) >> 16}, {VI_BOTTOM + 1, (XFB_AT + XFB_LINE) & 0xFFFF},
};

// 480p, as the game picks it with a component or digital cable
static const u16 PROGRESSIVE[][2] = {
    {VI_VERTICAL, 12 | 480 << 4},       // equalization, then 480 lines a frame
    {VI_ODD, 6}, {VI_ODD + 1, 48},
    {VI_EVEN, 6}, {VI_EVEN + 1, 48},
    {VI_BURST, 0x81D8}, {VI_BURST + 1, 0x81D8},
    {VI_BURST + 2, 0x81D8}, {VI_BURST + 3, 0x81D8},
    {VI_PICTURE, 42 << 8 | 42},         // 672 pixel lines, one after the other
    {VI_CLOCK, 1},
    {VI_BOTTOM, XFB_AT >> 16}, {VI_BOTTOM + 1, XFB_AT & 0xFFFF},
};

static bool progressive(void)
{
    return VI[VI_DTV] & 1;
}

static void video_set(const u16 (*const table)[2], const u32 count)
{
    for (u32 i = 0; i < count; ++i)
    {
        VI[table[i][0]] = table[i][1];
    }
}

static void video_start(void)
{
    VI[VI_DISPLAY] = 2;
    wait(RESET_HOLD);
    VI[VI_DISPLAY] = 0;
    video_set(VIDEO, sizeof(VIDEO) / sizeof(VIDEO[0]));
    if (progressive())
    {
        video_set(PROGRESSIVE, sizeof(PROGRESSIVE) / sizeof(PROGRESSIVE[0]));
        VI[VI_DISPLAY] = 5;
    }
    else
    {
        video_set(INTERLACED, sizeof(INTERLACED) / sizeof(INTERLACED[0]));
        VI[VI_DISPLAY] = 1;
    }
}

// Two pixels: each its own Y, sharing averaged Cb and Cr
static u32 pair(const u32 left, const u32 right)
{
    const u32 cb = ((left >> 8 & 0xFF) + (right >> 8 & 0xFF)) / 2, cr = ((left & 0xFF) + (right & 0xFF)) / 2;
    return (left >> 16) << 24 | cb << 16 | (right >> 16) << 8 | cr;
}

// The canvas onto the screen, unfiltered like the game's own picture
static void present(void)
{
    for (int y = 0; y < XFB_HEIGHT; ++y)
    {
        const u32* const row = CANVAS + y * XFB_WIDTH;
        u32* const out = XFB + y * XFB_WIDTH / 2;
        for (int x = 0; x < XFB_WIDTH; x += 2)
        {
            out[x / 2] = pair(row[x], row[x + 1]);
        }
    }
    flush(XFB, XFB_LINE * XFB_HEIGHT);
    if (!s_video)
    {
        video_start();
        s_video = 1;
    }
}

// Turns the picture off, so the game's VIInit sets up the video itself, its retrace interrupt included. Needed even
// without a page: a PAL console at 50 Hz leaves PAL on, which VIInit keeps, and the game's VIConfigure then stops at
// the NTSC mode the loader gave it.
static void screen_hide(void)
{
    VI[VI_DISPLAY] = 0;
}
