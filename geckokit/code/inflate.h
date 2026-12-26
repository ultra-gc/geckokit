// Inflate (RFC 1951) straight into the destination, which is its own window. more() gives the next piece of input,
// so a caller can read the disc while this unpacks. inflate_some stops where the output is full and goes on from
// there, so a stream can unpack through a window it slides (inflate_slide).

#ifndef INFLATE_H
#define INFLATE_H

#include "geckokit.h"

#define FAST_BITS 10                    // codes up to this long come from one table lookup
#define MAX_BITS 15

typedef struct
{
    unsigned short fast[1 << FAST_BITS];    // symbol << 4 | length by the next FAST_BITS bits, 0 for a longer code
    unsigned short count[MAX_BITS + 1];     // codes per length
    unsigned short first[MAX_BITS + 1];     // the first code of each length
    unsigned short index[MAX_BITS + 1];     // where each length starts in symbol
    unsigned short symbol[288];             // in the order of their codes
} Huffman;

typedef struct Inflate
{
    const unsigned char* in;
    const unsigned char* in_end;
    bool (*more)(struct Inflate* stream);   // sets in and in_end to the next input; false at its end
    unsigned char* start;
    unsigned char* out;
    unsigned char* out_end;
    unsigned int bits;                      // read ahead, the next one lowest
    int count;
    int padded;                             // zero bytes fed after the end of the input
    int state;                              // where the stream is (InflateState)
    bool last;                              // the block is the stream's last
    unsigned int stored;                    // bytes left of a stored block
    int literal;                            // decoded where the output was full, -1 for none
    int copy;                               // bytes left of a copy the full output cut off
    unsigned int distance;                  // its distance
    Huffman lengths, distances;
} Inflate;

enum InflateState { BLOCK_HEAD, STORED_BLOCK, CODED_BLOCK, STREAM_END };

static const unsigned short LENGTHS[29] = {3, 4, 5, 6, 7, 8, 9, 10, 11, 13, 15, 17, 19, 23, 27, 31, 35, 43, 51, 59,
                                           67, 83, 99, 115, 131, 163, 195, 227, 258};
static const unsigned char LENGTH_BITS[29] = {0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2, 3, 3, 3, 3, 4, 4, 4, 4,
                                              5, 5, 5, 5, 0};
static const unsigned short DISTANCES[30] = {1, 2, 3, 4, 5, 7, 9, 13, 17, 25, 33, 49, 65, 97, 129, 193, 257, 385,
                                             513, 769, 1025, 1537, 2049, 3073, 4097, 6145, 8193, 12289, 16385, 24577};

static int distance_bits(const int symbol)
{
    return symbol < 2 ? 0 : symbol / 2 - 1;
}

static void need(Inflate* const s, const int count)
{
    while (s->count < count)
    {
        unsigned int byte = 0;
        if (s->in != s->in_end || s->more(s))
        {
            byte = *s->in++;
        }
        else
        {
            ++s->padded;
        }
        s->bits |= byte << s->count;
        s->count += 8;
    }
}

static unsigned int take(Inflate* const s, const int count)
{
    need(s, count);
    const unsigned int value = s->bits & ((1u << count) - 1);
    s->bits >>= count;
    s->count -= count;
    return value;
}

// The canonical code of these lengths; false if they don't make a prefix code
static bool huffman(Huffman* const h, const unsigned char* const lengths, const int symbols)
{
    unsigned short next[MAX_BITS + 1];
    __builtin_memset(h->count, 0, sizeof(h->count));
    __builtin_memset(h->fast, 0, sizeof(h->fast));
    for (int i = 0; i < symbols; ++i)
    {
        ++h->count[lengths[i]];
    }
    h->count[0] = 0;
    int left = 1, code = 0, index = 0;
    for (int length = 1; length <= MAX_BITS; ++length)
    {
        left = (left << 1) - h->count[length];
        if (left < 0)
        {
            return 0;
        }
        code = (code + h->count[length - 1]) << 1;
        h->first[length] = next[length] = code;
        h->index[length] = index;
        index += h->count[length];
    }
    unsigned short at[MAX_BITS + 1];
    __builtin_memcpy(at, h->index, sizeof(at));
    for (int i = 0; i < symbols; ++i)
    {
        const int length = lengths[i];
        if (!length)
        {
            continue;
        }
        h->symbol[at[length]++] = i;
        if (length <= FAST_BITS)
        {
            // The stream holds a code's first bit lowest
            unsigned int reversed = 0;
            for (int bit = 0; bit < length; ++bit)
            {
                reversed |= (next[length] >> bit & 1) << (length - 1 - bit);
            }
            for (; reversed < 1 << FAST_BITS; reversed += 1 << length)
            {
                h->fast[reversed] = i << 4 | length;
            }
        }
        ++next[length];
    }
    return 1;
}

// The next symbol, or -1
static int decode(Inflate* const s, const Huffman* const h)
{
    need(s, MAX_BITS);
    const int entry = h->fast[s->bits & ((1 << FAST_BITS) - 1)];
    if (entry)
    {
        s->bits >>= entry & 15;
        s->count -= entry & 15;
        return entry >> 4;
    }
    unsigned int code = 0;
    for (int length = 1; length <= MAX_BITS; ++length)
    {
        code = code << 1 | (s->bits >> (length - 1) & 1);
        const unsigned int offset = code - h->first[length];
        if (offset < h->count[length])
        {
            s->bits >>= length;
            s->count -= length;
            return h->symbol[h->index[length] + offset];
        }
    }
    return -1;
}

static bool read_codes(Inflate* const s)
{
    static const unsigned char ORDER[19] = {16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15};
    unsigned char lengths[288 + 32];
    const int literals = take(s, 5) + 257, distances = take(s, 5) + 1, codes = take(s, 4) + 4;
    __builtin_memset(lengths, 0, 19);
    for (int i = 0; i < codes; ++i)
    {
        lengths[ORDER[i]] = take(s, 3);
    }
    // The code lengths' own code goes in s->lengths until the real one replaces it
    if (!huffman(&s->lengths, lengths, 19))
    {
        return 0;
    }
    for (int i = 0; i < literals + distances;)
    {
        const int symbol = decode(s, &s->lengths);
        if (symbol < 0 || (symbol == 16 && !i))
        {
            return 0;
        }
        int repeat = 1, length = symbol;
        if (symbol >= 16)
        {
            length = symbol == 16 ? lengths[i - 1] : 0;
            repeat = symbol == 16 ? 3 + take(s, 2) : symbol == 17 ? 3 + take(s, 3) : 11 + take(s, 7);
        }
        if (i + repeat > literals + distances)
        {
            return 0;
        }
        while (repeat--)
        {
            lengths[i++] = length;
        }
    }
    return huffman(&s->distances, lengths + literals, distances) && huffman(&s->lengths, lengths, literals);
}

static bool fixed_codes(Inflate* const s)
{
    unsigned char lengths[288];
    for (int i = 0; i < 288; ++i)
    {
        lengths[i] = i < 144 ? 8 : i < 256 ? 9 : i < 280 ? 7 : 8;
    }
    huffman(&s->lengths, lengths, 288);
    __builtin_memset(lengths, 5, 30);
    return huffman(&s->distances, lengths, 30);
}

#define FAST_INPUT 12                   // the most one length and distance take, with the read-ahead
#define FAST_ROOM 258                   // the longest copy

// inflate_block's loop without checks, while the input and the room hold a whole symbol. It leaves the rest (a long
// code, the end of the block, anything wrong) to the checked loop.
static void inflate_fast(Inflate* const s)
{
    const unsigned char* in = s->in;
    unsigned char* out = s->out;
    unsigned int bits = s->bits;
    int count = s->count;
    while (s->in_end - in >= FAST_INPUT && s->out_end - out >= FAST_ROOM)
    {
        while (count < 16)
        {
            bits |= (unsigned int)*in++ << count;
            count += 8;
        }
        int entry = s->lengths.fast[bits & ((1 << FAST_BITS) - 1)];
        if (entry && entry >> 4 < 256)
        {
            bits >>= entry & 15;
            count -= entry & 15;
            *out++ = entry >> 4;
            continue;
        }
        const int symbol = (entry >> 4) - 257;
        if (!entry || symbol < 0 || symbol >= 29)
        {
            break;
        }
        // Read on a copy, so stopping halfway leaves the stream where it was
        unsigned int ahead = bits >> (entry & 15);
        int left = count - (entry & 15);
        const unsigned char* next = in;
        while (left < 16)
        {
            ahead |= (unsigned int)*next++ << left;
            left += 8;
        }
        int length = LENGTHS[symbol] + (ahead & ((1 << LENGTH_BITS[symbol]) - 1));
        ahead >>= LENGTH_BITS[symbol];
        left -= LENGTH_BITS[symbol];
        entry = s->distances.fast[ahead & ((1 << FAST_BITS) - 1)];
        if (!entry || entry >> 4 >= 30)
        {
            break;
        }
        ahead >>= entry & 15;
        left -= entry & 15;
        while (left < 16)
        {
            ahead |= (unsigned int)*next++ << left;
            left += 8;
        }
        const int extra = distance_bits(entry >> 4);
        const unsigned int distance = DISTANCES[entry >> 4] + (ahead & ((1 << extra) - 1));
        if (distance > (unsigned int)(out - s->start))
        {
            break;
        }
        bits = ahead >> extra;
        count = left - extra;
        in = next;
        const unsigned char* from = out - distance;
        do
        {
            *out++ = *from++;
        } while (--length);
    }
    s->in = in;
    s->out = out;
    s->bits = bits;
    s->count = count;
}

// The block's symbols up to its end: 1 there, 0 where the output is full first, -1 for a bad one
static int inflate_block(Inflate* const s)
{
    for (;;)
    {
        if (s->literal >= 0 && s->out < s->out_end)
        {
            *s->out++ = s->literal;
            s->literal = -1;
        }
        for (; s->copy && s->out < s->out_end; --s->copy)
        {
            *s->out = *(s->out - s->distance);
            ++s->out;
        }
        if (s->literal >= 0 || s->copy)
        {
            return 0;
        }
        inflate_fast(s);
        int symbol = decode(s, &s->lengths);
        if (symbol < 256)
        {
            if (symbol < 0)
            {
                return -1;
            }
            s->literal = symbol;
            continue;
        }
        if (symbol == 256)
        {
            return 1;
        }
        symbol -= 257;
        if (symbol >= 29)
        {
            return -1;
        }
        const int length = LENGTHS[symbol] + take(s, LENGTH_BITS[symbol]);
        symbol = decode(s, &s->distances);
        if (symbol < 0 || symbol >= 30)
        {
            return -1;
        }
        s->distance = DISTANCES[symbol] + take(s, distance_bits(symbol));
        if (s->distance > (unsigned int)(s->out - s->start))
        {
            return -1;
        }
        s->copy = length;
    }
}

// Starts a stream into to, of size bytes
static void inflate_begin(Inflate* const s, unsigned char* const to, const unsigned int size)
{
    s->start = s->out = to;
    s->out_end = to + size;
    s->bits = s->count = s->padded = 0;
    s->state = BLOCK_HEAD;
    s->last = 0;
    s->literal = -1;
    s->copy = 0;
}

// Unpacks up to out_end: 1 at the end of the stream, 0 where the output is full first, -1 for a bad stream
static int inflate_some(Inflate* const s)
{
    for (;;)
    {
        if (s->state == BLOCK_HEAD && s->last)
        {
            s->state = STREAM_END;
        }
        if (s->state == STREAM_END)
        {
            return 1;
        }
        if (s->state == BLOCK_HEAD)
        {
            s->last = take(s, 1);
            const int type = take(s, 2);
            if (type == 0)
            {
                take(s, s->count & 7);
                s->stored = take(s, 16);
                if ((s->stored ^ take(s, 16)) != 0xFFFF)
                {
                    return -1;
                }
                s->state = STORED_BLOCK;
            }
            else if (type == 3 || !(type == 1 ? fixed_codes(s) : read_codes(s)))
            {
                return -1;
            }
            else
            {
                s->state = CODED_BLOCK;
            }
        }
        if (s->state == STORED_BLOCK)
        {
            for (; s->stored && s->out < s->out_end; --s->stored)
            {
                *s->out++ = take(s, 8);
            }
            if (s->stored)
            {
                return 0;
            }
        }
        else
        {
            const int block = inflate_block(s);
            if (block <= 0)
            {
                return block;
            }
        }
        s->state = BLOCK_HEAD;
    }
}

// Makes room in a full output: keeps its last keep bytes, the window, at its start. Inline, as not every game slides.
static inline void inflate_slide(Inflate* const s, const unsigned int keep)
{
    const unsigned char* from = s->out - keep;
    s->out = s->start;
    for (unsigned int i = 0; i < keep; ++i)
    {
        *s->out++ = *from++;
    }
}

// Exactly size bytes into to; false for a bad or short stream. The caller sets in, in_end and more.
static bool inflate(Inflate* const s, unsigned char* const to, const unsigned int size)
{
    inflate_begin(s, to, size);
    // Padding is only fine while it's still unread
    return inflate_some(s) == 1 && s->out == s->out_end && s->padded * 8 <= s->count;
}

#endif
