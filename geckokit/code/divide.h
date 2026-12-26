// 64-bit division, which gcc calls and libgcc would provide; FatFs needs it for exFAT file sizes

#ifndef GECKOKIT_DIVIDE_H
#define GECKOKIT_DIVIDE_H

static unsigned long long divide(const unsigned long long n, const unsigned long long d, unsigned long long* const rest)
{
    unsigned long long quotient = 0, left = 0;
    for (int bit = 63; bit >= 0; --bit)
    {
        left = left << 1 | (n >> bit & 1);
        if (left >= d)
        {
            left -= d;
            quotient |= 1ull << bit;
        }
    }
    *rest = left;
    return quotient;
}

unsigned long long __udivdi3(const unsigned long long n, const unsigned long long d)
{
    unsigned long long rest;
    return divide(n, d, &rest);
}

unsigned long long __umoddi3(const unsigned long long n, const unsigned long long d)
{
    unsigned long long rest;
    divide(n, d, &rest);
    return rest;
}

#endif
