// SD card reads and writes in 512-byte sectors over SPI on an EXI channel (SD Gecko in a memory card slot, SD2SP2,
// SP1), for boot.dol and game code (elm-chan.org/docs/mmc/mmc_e.html). The caller locks the channel; spi_sd_get uses
// SPI_SD_LOCK and SPI_SD_UNLOCK, which the caller can define before including this.

#ifndef GECKOKIT_SPI_SD_H
#define GECKOKIT_SPI_SD_H

#define SPI_SD_SECTOR 512
#define SPI_SD_EXI ((volatile unsigned int*)0xCC006800)    // 5 per channel: status, DMA address, length, control, data
#define SPI_SD_READ 0
#define SPI_SD_WRITE 1
#define SPI_SD_KEEP 0x405               // interrupt mask bits in the status word
#define SPI_SD_SLOW 0                   // 1 MHz, for the card's start
#define SPI_SD_FAST 5                   // 32 MHz, 16 if the card can't keep up
#define SPI_SD_TOKEN 0xFE               // before a single data block, read or write
#define SPI_SD_MANY 0xFC                // before each block of a multiple write
#define SPI_SD_STOP 0xFD                // after the last block
#define SPI_SD_ACCEPTED 0x05            // in a written block's data response
#define SPI_SD_TRIES 4
#define SPI_SD_BUSY 500                 // milliseconds a card may stay busy before a command
#define SPI_SD_WRITING 1500             // same after a written block, as libogc waits
#define SPI_SD_BUS (*(volatile unsigned int*)0x800000F8)
#define SPI_SD_GAMECUBE_BUS 162000000   // if not set
#define SPI_SD_MOST 64                  // max sectors per read stream under one channel lock
#define SPI_SD_FUNCTION static __attribute__((unused))   // gcc inlines only what each side uses

#ifndef SPI_SD_LOCK
#define SPI_SD_LOCK(card)
#define SPI_SD_UNLOCK(card)
#endif

typedef struct
{
    unsigned char channel, device;
    unsigned char speed;
    _Bool blocks;                       // addressed by sector (SDHC and up), not by byte
    const char* failed;                 // step where init failed, with the card's response in answer
    unsigned int answer;
} SpiCard;

SPI_SD_FUNCTION unsigned int spi_sd_ticks(void)
{
    unsigned int ticks;
    __asm__ volatile("mftb %0" : "=r"(ticks));
    return ticks;
}

SPI_SD_FUNCTION unsigned int spi_sd_ticks_of(const unsigned int milliseconds)
{
    return (SPI_SD_BUS ? SPI_SD_BUS : SPI_SD_GAMECUBE_BUS) / 4000 * milliseconds;
}

SPI_SD_FUNCTION volatile unsigned int* spi_sd_exi(const SpiCard* const card)
{
    return SPI_SD_EXI + card->channel * 5;
}

// Has a timeout: Dolphin never finishes a transfer with nothing selected, real hardware does
SPI_SD_FUNCTION unsigned int spi_sd_transfer(const SpiCard* const card, const unsigned int data, const int bytes,
                                           const int mode)
{
    volatile unsigned int* const exi = spi_sd_exi(card);
    exi[4] = data;
    exi[3] = (bytes - 1) << 4 | mode << 2 | 1;
    for (int wait = 100000; exi[3] & 1 && wait > 0; --wait)
    {
    }
    return exi[4];
}

SPI_SD_FUNCTION unsigned char spi_sd_byte(const SpiCard* const card)
{
    return spi_sd_transfer(card, ~0u, 1, SPI_SD_READ) >> 24;
}

// Selects the card, or runs the clock with nothing selected
SPI_SD_FUNCTION void spi_sd_select(const SpiCard* const card, const _Bool on)
{
    volatile unsigned int* const exi = spi_sd_exi(card);
    exi[0] = (exi[0] & SPI_SD_KEEP) | card->speed << 4 | (on ? 1 << (7 + card->device) : 0);
}

// Deselects the card and clocks one more byte, which it needs to release the line
SPI_SD_FUNCTION void spi_sd_end(const SpiCard* const card)
{
    spi_sd_select(card, 0);
    spi_sd_byte(card);
    spi_sd_exi(card)[0] &= SPI_SD_KEEP;
}

// Stops any transfer still running: Dolphin never finishes the clock byte after deselecting, and the SDK's EXIInit
// waits for every channel to be idle
SPI_SD_FUNCTION void spi_sd_idle(const SpiCard* const card)
{
    spi_sd_exi(card)[3] = 0;
}

// The device's EXI ID: all ones for an SD card or an empty port, its own ID for a memory card or adapter
SPI_SD_FUNCTION unsigned int spi_sd_id(SpiCard* const card)
{
    const unsigned char speed = card->speed;
    card->speed = SPI_SD_SLOW;
    spi_sd_select(card, 1);
    spi_sd_transfer(card, 0, 2, SPI_SD_WRITE);
    const unsigned int id = spi_sd_transfer(card, 0, 4, SPI_SD_READ);
    spi_sd_select(card, 0);
    spi_sd_exi(card)[0] &= SPI_SD_KEEP;
    card->speed = speed;
    return id;
}

// The first byte other than skip within half a second, or skip. One more byte is read after the timeout, so a thread
// that was preempted for that long still gets the card's response.
SPI_SD_FUNCTION unsigned char spi_sd_until(const SpiCard* const card, const unsigned char skip)
{
    const unsigned int start = spi_sd_ticks(), limit = spi_sd_ticks_of(500);
    unsigned char got;
    _Bool late;
    do
    {
        late = spi_sd_ticks() - start >= limit;
        got = spi_sd_byte(card);
    } while (got == skip && !late);
    return got;
}

// 0xFF once the card stops being busy within milliseconds, else the last byte. A card releases the line mid-byte, so
// 0x03 still counts as busy. One more byte is read after the timeout, as in spi_sd_until.
SPI_SD_FUNCTION unsigned char spi_sd_ready(const SpiCard* const card, const unsigned int milliseconds)
{
    const unsigned int start = spi_sd_ticks(), limit = spi_sd_ticks_of(milliseconds);
    unsigned char got;
    _Bool late;
    do
    {
        late = spi_sd_ticks() - start >= limit;
        got = spi_sd_byte(card);
    } while (got != 0xFF && !late);
    return got;
}

SPI_SD_FUNCTION unsigned char spi_sd_crc7(const unsigned char* const data, const int length)
{
    unsigned char crc = 0;
    for (int i = 0; i < length; ++i)
    {
        for (int bit = 7; bit >= 0; --bit)
        {
            crc = crc << 1 ^ (((crc >> 6 ^ data[i] >> bit) & 1) ? 0x09 : 0);
        }
    }
    return crc & 0x7F;
}

SPI_SD_FUNCTION unsigned short spi_sd_crc16(const unsigned char* const data, const int length)
{
    static const unsigned short NIBBLES[16] = {0x0000, 0x1021, 0x2042, 0x3063, 0x4084, 0x50A5, 0x60C6, 0x70E7,
                                               0x8108, 0x9129, 0xA14A, 0xB16B, 0xC18C, 0xD1AD, 0xE1CE, 0xF1EF};
    unsigned short crc = 0;
    for (int i = 0; i < length; ++i)
    {
        crc = crc << 4 ^ NIBBLES[(crc >> 12 ^ data[i] >> 4) & 15];
        crc = crc << 4 ^ NIBBLES[(crc >> 12 ^ data[i]) & 15];
    }
    return crc;
}

// A command's R1 (0 ok, 1 still initializing), or 0xFF with no response. The card stays selected for the data.
SPI_SD_FUNCTION unsigned char spi_sd_command(const SpiCard* const card, const int command, const unsigned int argument)
{
    unsigned char packet[6] = {0x40 | command, argument >> 24, argument >> 16, argument >> 8, argument};
    packet[5] = spi_sd_crc7(packet, 5) << 1 | 1;
    spi_sd_select(card, 1);
    // Fail if still busy, except for CMD0 and CMD12, which can come at any time
    if (command != 0 && command != 12 && spi_sd_ready(card, SPI_SD_BUSY) != 0xFF)
    {
        return 0xFF;
    }
    spi_sd_transfer(card, (unsigned int)packet[0] << 24 | packet[1] << 16 | packet[2] << 8 | packet[3], 4,
                    SPI_SD_WRITE);
    spi_sd_transfer(card, (unsigned int)packet[4] << 24 | packet[5] << 16, 2, SPI_SD_WRITE);
    if (command == 12)
    {
        spi_sd_byte(card);
    }
    for (int i = 0; i < 10; ++i)
    {
        const unsigned char r1 = spi_sd_byte(card);
        if (!(r1 & 0x80))
        {
            return r1;
        }
    }
    return 0xFF;
}

SPI_SD_FUNCTION unsigned char spi_sd_simple(const SpiCard* const card, const int command, const unsigned int argument)
{
    const unsigned char r1 = spi_sd_command(card, command, argument);
    spi_sd_end(card);
    return r1;
}

SPI_SD_FUNCTION _Bool spi_sd_failed(SpiCard* const card, const char* const step, const unsigned int answer)
{
    card->failed = step;
    card->answer = answer;
    return 0;
}

// CMD6 to switch to high speed (32 MHz is within it); true if the card switched. The response is a 64-byte block, and
// the low nibble of byte 16 is function group 1's current mode.
SPI_SD_FUNCTION _Bool spi_sd_high_speed(const SpiCard* const card)
{
    unsigned char status[64];
    _Bool read = !spi_sd_command(card, 6, 0x80FFFFF1) && spi_sd_until(card, 0xFF) == SPI_SD_TOKEN;
    for (int i = 0; read && i < (int)sizeof(status); i += 4)
    {
        const unsigned int word = spi_sd_transfer(card, ~0u, 4, SPI_SD_READ);
        __builtin_memcpy(status + i, &word, 4);
    }
    read = read && spi_sd_transfer(card, ~0u, 2, SPI_SD_READ) >> 16 == spi_sd_crc16(status, sizeof(status));
    spi_sd_end(card);
    return read && (status[16] & 0xF) == 1;
}

// Initializes the card for 512-byte block reads; false with the failing step in failed
SPI_SD_FUNCTION _Bool spi_sd_start(SpiCard* const card)
{
    card->speed = SPI_SD_SLOW;
    spi_sd_select(card, 0);
    for (int i = 0; i < 3; ++i)
    {
        spi_sd_transfer(card, ~0u, 4, SPI_SD_WRITE);    // at least 74 clocks before the first command
    }
    spi_sd_exi(card)[0] &= SPI_SD_KEEP;
    unsigned char r1 = 0xFF;
    for (int i = 0; i < SPI_SD_TRIES && r1 != 1; ++i)
    {
        r1 = spi_sd_simple(card, 0, 0);
    }
    if (r1 != 1)
    {
        return spi_sd_failed(card, "CMD0", r1);
    }
    // Version 2 cards echo the voltage and pattern, version 1 cards reject CMD8
    r1 = spi_sd_command(card, 8, 0x1AA);
    const unsigned int echo = r1 == 1 ? spi_sd_transfer(card, ~0u, 4, SPI_SD_READ) : 0;
    spi_sd_end(card);
    const _Bool version2 = r1 == 1;
    if (version2 ? (echo & 0xFFF) != 0x1AA : r1 != 5)
    {
        return spi_sd_failed(card, "CMD8", r1);
    }
    r1 = spi_sd_simple(card, 59, 1);
    if (r1 > 1)
    {
        return spi_sd_failed(card, "CMD59", r1);
    }
    // Polls for a second, with one last try after it like spi_sd_until. MMC cards reject ACMD41 and use CMD1.
    unsigned int start = spi_sd_ticks();
    const unsigned int limit = spi_sd_ticks_of(1000);
    _Bool late, mmc = 0;
    do
    {
        late = spi_sd_ticks() - start >= limit;
        if (mmc)
        {
            r1 = spi_sd_simple(card, 1, 0);
            continue;
        }
        r1 = spi_sd_simple(card, 55, 0);
        r1 = r1 > 1 ? r1 : spi_sd_simple(card, 41, version2 ? 1 << 30 : 0);
        mmc = !version2 && r1 & 0x04;
        if (mmc)
        {
            // CMD1 gets a full second of its own
            r1 = 1;
            late = 0;
            start = spi_sd_ticks();
        }
    } while (r1 == 1 && !late);
    if (r1)
    {
        return spi_sd_failed(card, mmc ? "CMD1" : "ACMD41", r1);
    }
    // Set only at the end, since reads may use the card while it restarts
    _Bool blocks = 0;
    if (version2)
    {
        r1 = spi_sd_command(card, 58, 0);
        const unsigned int ocr = spi_sd_transfer(card, ~0u, 4, SPI_SD_READ);
        spi_sd_end(card);
        if (r1)
        {
            return spi_sd_failed(card, "CMD58", r1);
        }
        blocks = ocr >> 30 & 1;
    }
    r1 = blocks ? 0 : spi_sd_simple(card, 16, SPI_SD_SECTOR);
    if (r1)
    {
        return spi_sd_failed(card, "CMD16", r1);
    }
    card->blocks = blocks;
    // Run at 32 MHz even if the switch failed, like Deluxe: a bad bit fails the CRC and reads fall back to 16 MHz
    if (!mmc)
    {
        spi_sd_high_speed(card);
    }
    card->speed = SPI_SD_FAST;
    return 1;
}

// One data block into to, checked against its CRC
SPI_SD_FUNCTION _Bool spi_sd_block(const SpiCard* const card, unsigned char* const to)
{
    if (spi_sd_until(card, 0xFF) != SPI_SD_TOKEN)
    {
        return 0;
    }
    for (int i = 0; i < SPI_SD_SECTOR; i += 4)
    {
        const unsigned int word = spi_sd_transfer(card, ~0u, 4, SPI_SD_READ);
        __builtin_memcpy(to + i, &word, 4);
    }
    return spi_sd_transfer(card, ~0u, 2, SPI_SD_READ) >> 16 == spi_sd_crc16(to, SPI_SD_SECTOR);
}

// Reads count sectors in one stream, or with a single read when count is 1
SPI_SD_FUNCTION _Bool spi_sd_read(const SpiCard* const card, const unsigned int sector, const unsigned int count,
                                unsigned char* const to)
{
    const unsigned int at = sector * (card->blocks ? 1 : SPI_SD_SECTOR);
    if (count == 1)
    {
        const _Bool read = !spi_sd_command(card, 17, at) && spi_sd_block(card, to);
        spi_sd_end(card);
        return read;
    }
    _Bool read = !spi_sd_command(card, 18, at);
    for (unsigned int i = 0; read && i < count; ++i)
    {
        read = spi_sd_block(card, to + i * SPI_SD_SECTOR);
    }
    read = !spi_sd_command(card, 12, 0) && read;
    read = spi_sd_ready(card, SPI_SD_BUSY) == 0xFF && read;
    spi_sd_end(card);
    return read;
}

// Reads count sectors in pieces, each under its own lock: single blocks on channel 0, so the clock and the network
// adapter get the channel back in between, else streams of up to SPI_SD_MOST
SPI_SD_FUNCTION _Bool spi_sd_pieces(const SpiCard* const card, const unsigned int sector, const unsigned int count,
                                  unsigned char* const to)
{
    const unsigned int most = card->channel ? SPI_SD_MOST : 1;
    _Bool read = 1;
    for (unsigned int i = 0; read && i < count; i += most)
    {
        SPI_SD_LOCK(card);
        read = spi_sd_read(card, sector + i, count - i < most ? count - i : most, to + i * SPI_SD_SECTOR);
        SPI_SD_UNLOCK(card);
    }
    return read;
}

// Reads count sectors with retries: once more at the same speed, then at 16 MHz (a card that can't do 32 fails the
// CRC), then after restarting the card at the lower speed
SPI_SD_FUNCTION _Bool spi_sd_get(SpiCard* const card, const unsigned int sector, const unsigned int count,
                               unsigned char* const to)
{
    if (spi_sd_pieces(card, sector, count, to) || spi_sd_pieces(card, sector, count, to))
    {
        return 1;
    }
    if (card->speed == SPI_SD_FAST)
    {
        card->speed = SPI_SD_FAST - 1;
        if (spi_sd_pieces(card, sector, count, to))
        {
            return 1;
        }
    }
    const unsigned char speed = card->speed;
    SPI_SD_LOCK(card);
    const _Bool started = spi_sd_start(card);
    SPI_SD_UNLOCK(card);
    card->speed = speed;
    return started && spi_sd_pieces(card, sector, count, to);
}

// Writes one block with its token and CRC; true once the card accepted and wrote it, else the step and the card's
// response in failed and answer
SPI_SD_FUNCTION _Bool spi_sd_put(SpiCard* const card, const unsigned char token, const unsigned char* const from)
{
    spi_sd_transfer(card, (unsigned int)token << 24, 1, SPI_SD_WRITE);
    for (int i = 0; i < SPI_SD_SECTOR; i += 4)
    {
        unsigned int word;
        __builtin_memcpy(&word, from + i, 4);
        spi_sd_transfer(card, word, 4, SPI_SD_WRITE);
    }
    spi_sd_transfer(card, (unsigned int)spi_sd_crc16(from, SPI_SD_SECTOR) << 16, 2, SPI_SD_WRITE);
    // Like libogc, wait out the idle bytes a slow card sends before the data response
    const unsigned char answer = spi_sd_until(card, 0xFF);
    if ((answer & 0x1F) != SPI_SD_ACCEPTED)
    {
        return spi_sd_failed(card, "DATA", answer);
    }
    const unsigned char done = spi_sd_ready(card, SPI_SD_WRITING);
    return done == 0xFF || spi_sd_failed(card, "BUSY", done);
}

// Writes count sectors from from, with a single write when count is 1
SPI_SD_FUNCTION _Bool spi_sd_write(SpiCard* const card, const unsigned int sector, const unsigned int count,
                                   const unsigned char* const from)
{
    const unsigned int at = sector * (card->blocks ? 1 : SPI_SD_SECTOR);
    const unsigned char r1 = spi_sd_command(card, count == 1 ? 24 : 25, at);
    _Bool written = !r1 || spi_sd_failed(card, count == 1 ? "CMD24" : "CMD25", r1);
    if (written)
    {
        spi_sd_byte(card);
    }
    for (unsigned int i = 0; written && i < count; ++i)
    {
        written = spi_sd_put(card, count == 1 ? SPI_SD_TOKEN : SPI_SD_MANY, from + i * SPI_SD_SECTOR);
    }
    if (count > 1)
    {
        spi_sd_transfer(card, (unsigned int)SPI_SD_STOP << 24, 1, SPI_SD_WRITE);
        spi_sd_byte(card);
        written = spi_sd_ready(card, SPI_SD_WRITING) == 0xFF && written;
    }
    spi_sd_end(card);
    return written;
}

#endif
