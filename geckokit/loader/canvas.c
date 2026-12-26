// Drawing on the canvas: fills, pictures and lines of letters (both made by art.py), and text built up in a buffer.

static void fill(const int left, const int top, const int right, const int bottom, const u32 color)
{
    for (int y = top; y < bottom; ++y)
    {
        for (int x = left; x < right; ++x)
        {
            CANVAS[y * XFB_WIDTH + x] = color;
        }
    }
}

// over on top of under, with alpha from 0 to 255
static u32 mix(const u32 under, const u32 over, const u32 alpha)
{
    u32 out = 0;
    for (int shift = 0; shift < 24; shift += 8)
    {
        out |= ((under >> shift & 0xFF) * (255 - alpha) + (over >> shift & 0xFF) * alpha + 127) / 255 << shift;
    }
    return out;
}

static void paint(const int x, const int y, const u32 color, const u32 alpha)
{
    if (x >= 0 && x < XFB_WIDTH && y >= 0 && y < XFB_HEIGHT && alpha)
    {
        CANVAS[y * XFB_WIDTH + x] = mix(CANVAS[y * XFB_WIDTH + x], color, alpha);
    }
}

// Columns from to from + count of a picture (opacity in the high byte), at x and y
static void picture(const u32* const pixels, const int width, const int height, const int from, const int count,
                    const int x, const int y)
{
    for (int row = 0; row < height; ++row)
    {
        for (int column = 0; column < count; ++column)
        {
            const u32 pixel = pixels[row * width + from + column];
            paint(x + column, y + row, pixel & 0xFFFFFF, pixel >> 24);
        }
    }
}

#define WHOLE(name) &name[0][0], sizeof(name[0]) / 4, sizeof(name) / sizeof(name[0]), 0, sizeof(name[0]) / 4

// Letters at one size (art.py), and the color of their outline
typedef struct
{
    const Letter* letters;
    const u8* pixels;
    int cell, cap_top, cap_height;
    u32 outline;
} Size;

// Lower case as upper case; 0 for a letter the font doesn't have
static const Letter* letter_of(const Size* const size, char c)
{
    c = c >= 'a' && c <= 'z' ? c - 'a' + 'A' : c;
    return c >= LETTER_FIRST && c <= LETTER_LAST ? &size->letters[c - LETTER_FIRST] : 0;
}

static int words_width(const Size* const size, const char* text)
{
    int width = 0;
    for (; *text; ++text)
    {
        const Letter* const letter = letter_of(size, *text);
        width += letter ? letter->advance : 0;
    }
    return width;
}

// A line of letters with the top of the capitals at y, shaded from top to bottom. All outlines are drawn first, so
// one doesn't cut into the letter before it.
static void words(const Size* const size, const char* const line, const int x, const int y, const u32 top,
                  const u32 bottom)
{
    for (int fills = 0; fills < 2; ++fills)
    {
        int pen = x;
        for (const char* c = line; *c; ++c)
        {
            const Letter* const letter = letter_of(size, *c);
            if (!letter)
            {
                continue;
            }
            const u8* const pixels = size->pixels + letter->at;
            for (int row = 0; row < size->cell; ++row)
            {
                const int down = row - size->cap_top;
                const int part = down < 0 ? 0 : down > size->cap_height ? size->cap_height : down;
                const u32 color = fills ? mix(top, bottom, part * 255 / size->cap_height) : size->outline;
                for (int column = 0; column < letter->width; ++column)
                {
                    const u8 pixel = pixels[row * letter->width + column];
                    paint(pen + letter->left + column, y - size->cap_top + row, color,
                          (fills ? pixel >> 4 : pixel & 0xF) * 17);
                }
            }
            pen += letter->advance;
        }
    }
}

static void words_middle(const Size* const size, const char* const line, const int y, const u32 top, const u32 bottom)
{
    words(size, line, (XFB_WIDTH - words_width(size, line)) / 2, y, top, bottom);
}

// Appends to a line being built; each returns the new end
static char* put(char* to, const char* text)
{
    while (*text)
    {
        *to++ = *text++;
    }
    *to = 0;
    return to;
}

static inline char* put_number(char* to, const int number)
{
    char digits[10];
    int count = 0;
    u32 left = number < 0 ? -(u32)number : (u32)number;
    do
    {
        digits[count++] = '0' + left % 10;
        left /= 10;
    } while (left);
    to = number < 0 ? put(to, "-") : to;
    while (count)
    {
        *to++ = digits[--count];
    }
    *to = 0;
    return to;
}

static inline char* put_hex(char* to, const u32 number)
{
    for (int shift = 12; shift >= 0; shift -= 4)
    {
        *to++ = "0123456789abcdef"[number >> shift & 0xF];
    }
    *to = 0;
    return to;
}
