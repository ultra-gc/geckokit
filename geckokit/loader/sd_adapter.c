// An SD card over SPI in a memory card slot or serial port (SD Gecko, SD2SP2), through spi_sd.h. Included by storage.c.

static SpiCard s_spi;

static bool sd_adapter_sectors(const u32 sector, const u32 count, u8* const to)
{
    return spi_sd_get(&s_spi, sector, count, to);
}

// An SD card or an empty port reads as all ones; a memory card or network adapter doesn't
static bool sd_adapter_start(const Storage* const storage)
{
    s_spi = (SpiCard){storage->channel, storage->device, SPI_SD_SLOW, 0, 0, 0};
    const bool started = spi_sd_id(&s_spi) == ~0u && spi_sd_start(&s_spi) && sd_adapter_sectors(0, 1, s_bounce);
    s_card.blocks = s_spi.blocks;
    return started;
}

static bool sd_adapter_write(const u32 sector, const u32 count, const u8* const from)
{
    return spi_sd_write(&s_spi, sector, count, from);
}

static void sd_adapter_stop(void)
{
    spi_sd_idle(&s_spi);
}

static const Provider SD_ADAPTER = {ISO_SPI,         sd_adapter_start, sd_adapter_sectors, sd_adapter_write,
                                    sd_adapter_stop, s_bounce,         ISO_SECTOR,         1};

// A memory card in slot A: its EXI ID is its size in megabits, where an SD card or an empty slot gives all ones
static inline bool memory_card_there(void)
{
    SpiCard slot = {0, 0, SPI_SD_SLOW, 0, 0, 0};
    const u32 id = spi_sd_id(&slot);
    spi_sd_idle(&slot);
    return id && !(id & 0xFFFF0000);
}
