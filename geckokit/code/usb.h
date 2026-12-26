// A USB drive in Wii mode through IOS58's /dev/usb/ven (ios.h), for boot.dol and game code, in 512-byte sectors: the
// first bulk-only SCSI drive, found and read as Double Dash Deluxe does. After the Homebrew Channel reloads IOS, IOS
// answers the first device list request at once and later ones only when a device comes or goes. So boot.dol parks
// the request with IOS each time, and the game takes boot.dol's list and file descriptor from USB_WORK instead.

#ifndef GECKOKIT_USB_H
#define GECKOKIT_USB_H

#include "ios.h"

#define USB_SECTOR 512
#define USB_WORK 0x9100C000             // MEM2 after ISO_BOUNCE, as IOS's USB takes MEM2 only; the game leaves it alone
#define USB_BOUNCE ((unsigned char*)0x9100D000)     // for buffers in MEM1
#define USB_BOUNCE_SIZE 0x4000
#define USB_MOST 64                     // sectors per command, so a transfer's length fits its 16 bits
#define USB_MAGIC 0x55534231            // USB1: the list and descriptor in USB_WORK are good
#define USB_OPEN_WAIT 2                 // seconds to wait for IOS to have the USB ready
#define USB_LIST_WAIT 1000              // milliseconds to wait for the first list with a device in it
#define USB_READY_WAIT 5000             // milliseconds a drive may spin up
#define USB_TRIES 5                     // per command, as in Deluxe
#define USB_DEVICES 32
#define USB_GET_DEVICE_CHANGE 1
#define USB_GET_DEVICE_INFO 3
#define USB_ATTACH_FINISH 6
#define USB_SET_ALTERNATE 7
#define USB_SUSPEND_RESUME 0x10
#define USB_CONTROL 0x12                // ioctlv
#define USB_BULK 0x15
#define USB_IN 0x80                     // in an endpoint address
#define USB_MASS_STORAGE 0x08           // interface class, subclass and protocol
#define USB_SCSI 0x06
#define USB_BULK_ONLY 0x50
#define USB_GET_MAX_LUN 0xFE            // class requests to the interface
#define USB_RESET 0xFF
#define USB_CLEAR_FEATURE 1             // standard request to an endpoint, for its halt
#define USB_CBW 0x43425355              // USBC, the command block wrapper's signature
#define USB_CSW 0x53425355              // USBS, the status's
#define SCSI_TEST_UNIT_READY 0x00
#define SCSI_REQUEST_SENSE 0x03
#define SCSI_INQUIRY 0x12
#define SCSI_READ_CAPACITY 0x25
#define SCSI_READ 0x28
#define SCSI_WRITE 0x2A
#define SCSI_SYNC 0x35
#define SCSI_NOT_READY 2                // sense keys
#define SCSI_UNIT_ATTENTION 6

// How far the last usb_open got, for boot.dol's storage page
enum
{
    USB_UNTRIED,
    USB_NO_IOS,                         // /dev/usb/ven didn't open
    USB_NOTHING,                        // no devices
    USB_NO_DRIVE,                       // devices, none of them a drive
    USB_NO_ANSWER,                      // the drive didn't answer
    USB_BIG_SECTORS,                    // not 512 bytes
    USB_READY,
};

typedef struct
{
    unsigned char state, devices, sense;
    int error;                          // the last failed IOS result
    unsigned short vendor, product;     // the drive's, or the first device's
    unsigned int block_size, blocks;
} UsbState;

// In USB_WORK, each part 32-byte aligned for IOS
typedef struct
{
    IosRequest change;                  // the parked GET_DEVICE_CHANGE
    unsigned char changed[0x180];       // its answer
    unsigned char list[0x180];          // the devices, 12 bytes each: id, vendor, product, unused, interface, settings
    unsigned char transfer[0x20];
    IosVector vectors[4];               // of the transfer, which IOS reads with them
    unsigned char in[0x20];
    unsigned char info[0xC0];           // GET_DEVICE_INFO's: descriptors of the device, interface and endpoints
    unsigned char command[0x20];
    unsigned char status[0x20];
    unsigned char answer[0x40];
    unsigned int magic;
    int fd, listed;
    _Bool parked;
} UsbWork;

#define USB_W ((UsbWork*)USB_WORK)

static UsbState s_usb STATE;
static unsigned int s_usb_id STATE, s_usb_tag STATE;
static unsigned char s_usb_interface STATE, s_usb_in STATE, s_usb_out STATE, s_usb_lun STATE;
static _Bool s_usb_open STATE, s_usb_waited STATE, s_usb_absent STATE;

static inline unsigned int usb_big(const unsigned char* const at)
{
    return at[0] << 24 | at[1] << 16 | at[2] << 8 | at[3];
}

static inline unsigned int usb_little(const unsigned char* const at)
{
    return at[3] << 24 | at[2] << 16 | at[1] << 8 | at[0];
}

static inline void usb_put_big(unsigned char* const at, const unsigned int value, const unsigned int bytes)
{
    for (unsigned int i = 0; i < bytes; ++i)
    {
        at[i] = value >> 8 * (bytes - 1 - i);
    }
}

static inline void usb_put_little(unsigned char* const at, const unsigned int value)
{
    at[0] = value;
    at[1] = value >> 8;
    at[2] = value >> 16;
    at[3] = value >> 24;
}

static inline int usb_checked(const int result)
{
    s_usb.error = result < 0 ? result : s_usb.error;
    return result;
}

// An ioctl on a device: its id and value in USB_W->in, out to USB_W->info
static inline _Bool usb_ioctl(const unsigned int command, const unsigned int id, const unsigned int value,
                              const unsigned int out_size)
{
    UsbWork* const w = USB_W;
    __builtin_memset(w->in, 0, sizeof(w->in));
    usb_put_big(w->in, id, 4);
    usb_put_big(w->in + 8, value, 4);
    return usb_checked(ios_ioctl(w->fd, command, w->in, sizeof(w->in), out_size ? w->info : 0, out_size)) >= 0;
}

// Sends the transfer in USB_W->transfer with its data; returns IOS's result
static inline int usb_transfer(const unsigned int command, const _Bool out, void* const data, const unsigned int size)
{
    UsbWork* const w = USB_W;
    w->vectors[0] = (IosVector){ios_physical(w->transfer), sizeof(w->transfer) + sizeof(w->vectors)};
    w->vectors[1] = (IosVector){ios_physical(data), size};
    ios_flush(w->transfer, sizeof(w->transfer));
    ios_flush(data, size);
    const int result = usb_checked(ios_ioctlv(w->fd, command, out ? 2 : 1, !out, w->vectors));
    ios_flush(data, size);
    return result;
}

static inline _Bool usb_bulk(const _Bool out, void* const data, const unsigned int size)
{
    unsigned char* const t = USB_W->transfer;
    __builtin_memset(t, 0, sizeof(USB_W->transfer));
    usb_put_big(t, s_usb_id, 4);
    usb_put_big(t + 8, (unsigned int)data, 4);
    usb_put_big(t + 0xC, size, 2);
    t[0x12] = out ? s_usb_out : s_usb_in;
    return usb_transfer(USB_BULK, out, data, size) == (int)size;
}

// A control transfer: type is the request type byte, with USB_IN for size bytes into USB_W->answer
static inline _Bool usb_control(const unsigned char type, const unsigned char request, const unsigned int index,
                                const unsigned int size)
{
    unsigned char* const t = USB_W->transfer;
    unsigned char* const answer = USB_W->answer;
    __builtin_memset(t, 0, sizeof(USB_W->transfer));
    usb_put_big(t, s_usb_id, 4);
    t[8] = type;
    t[9] = request;
    usb_put_big(t + 0xC, index, 2);
    usb_put_big(t + 0xE, size, 2);
    usb_put_big(t + 0x10, (unsigned int)answer, 4);
    return usb_transfer(USB_CONTROL, !(type & USB_IN), answer, size) == 8 + (int)size;
}

// The drive's logical units; one if it doesn't say, as USB allows
static inline unsigned int usb_units(void)
{
    return usb_control(USB_IN | 1 << 5 | 1, USB_GET_MAX_LUN, s_usb_interface, 1) && USB_W->answer[0] < 16
               ? USB_W->answer[0] + 1u
               : 1;
}

// After a failed transfer: a Bulk-Only Mass Storage Reset and the endpoints' halt cleared, so the next command starts
// clean
static inline void usb_recover(void)
{
    usb_control(1 << 5 | 1, USB_RESET, s_usb_interface, 0);
    usb_control(2, USB_CLEAR_FEATURE, s_usb_in, 0);
    usb_control(2, USB_CLEAR_FEATURE, s_usb_out, 0);
}

// A SCSI command with size bytes of data to or from data (MEM2, 32-byte aligned), over bulk-only transport
static inline _Bool usb_scsi(const _Bool write, const unsigned char* const command, const unsigned int command_size,
                             void* const data, const unsigned int size)
{
    UsbWork* const w = USB_W;
    unsigned char* const block = w->command;
    __builtin_memset(block, 0, sizeof(w->command));
    usb_put_little(block, USB_CBW);
    usb_put_little(block + 4, ++s_usb_tag);
    usb_put_little(block + 8, size);
    block[12] = write ? 0 : USB_IN;
    block[13] = s_usb_lun;
    block[14] = command_size;
    __builtin_memcpy(block + 15, command, command_size);
    if (!usb_bulk(1, block, 31) || (size && !usb_bulk(write, data, size)) || !usb_bulk(0, w->status, 13))
    {
        usb_recover();
        return 0;
    }
    return usb_little(w->status) == USB_CSW && usb_little(w->status + 4) == s_usb_tag && !usb_little(w->status + 8) &&
           !w->status[12];
}

static inline _Bool usb_scsi_6(const unsigned char code, const unsigned char fourth, const unsigned int size)
{
    const unsigned char command[6] = {code, code == SCSI_INQUIRY ? s_usb_lun << 5 : 0, 0, 0, fourth, 0};
    return usb_scsi(0, command, sizeof(command), size ? USB_W->answer : 0, size);
}

// Test Unit Ready, then Inquiry for a disk
static inline _Bool usb_unit_ready(void)
{
    return usb_scsi_6(SCSI_TEST_UNIT_READY, 0, 0) && usb_scsi_6(SCSI_INQUIRY, 36, 36) && !(USB_W->answer[0] & 0x1F);
}

// GET_DEVICE_CHANGE into USB_W->change, written again each time as IOS's answer overwrites the request
static inline void usb_ask_change(void)
{
    USB_W->change = (IosRequest){.command = IOS_IOCTL, .fd = USB_W->fd,
                                 .arguments = {USB_GET_DEVICE_CHANGE, 0, 0, ios_physical(USB_W->changed),
                                               sizeof(USB_W->changed)}};
}

// Takes a new device list when IOS has one, and parks the request for the next. False without /dev/usb/ven.
static inline _Bool usb_list(void)
{
    static const char path[] __attribute__((aligned(32))) = "/dev/usb/ven";
    UsbWork* const w = USB_W;
    ios_start();
    if (s_usb_absent)
    {
        return 0;
    }
    if (w->magic != USB_MAGIC)
    {
        int fd = ios_open(path);
        for (const unsigned int start = ios_ticks();
             fd == IOS_NO_DEVICE && ios_ticks() - start < IOS_BUS_CLOCK / 4 * USB_OPEN_WAIT;)
        {
            ios_pause(100);
            fd = ios_open(path);
        }
        if (fd < 0)
        {
            s_usb.state = USB_NO_IOS;
            s_usb.error = fd;
            s_usb_absent = 1;
            return 0;
        }
        w->fd = fd;
        w->listed = 0;
        w->magic = USB_MAGIC;
        usb_ask_change();
        w->parked = ios_park(&w->change);
        return 1;
    }
    if (!w->parked || s_ios_parked != &w->change || !ios_answered())
    {
        return 1;
    }
    // A failed answer would come again at once
    w->parked = w->change.result >= 0;
    if (!w->parked)
    {
        return 1;
    }
    w->listed = w->change.result <= USB_DEVICES ? w->change.result : 0;
    __builtin_memcpy(w->list, w->changed, sizeof(w->list));
    usb_checked(ios_ioctl(w->fd, USB_ATTACH_FINISH, 0, 0, 0, 0));
    ios_flush(w->changed, sizeof(w->changed));
    usb_ask_change();
    w->parked = ios_park(&w->change);
    return 1;
}

// Wakes the device at entry and takes it if it's a bulk-only SCSI drive; else puts it back to sleep
static inline _Bool usb_take(const unsigned char* const entry)
{
    const unsigned int id = usb_big(entry), settings = entry[11] ? entry[11] : 1;
    const unsigned char* const info = USB_W->info;
    if (!usb_ioctl(USB_SUSPEND_RESUME, id, 1, 0))
    {
        return 0;
    }
    s_usb_id = id;
    for (unsigned int setting = 0; setting < settings; ++setting)
    {
        if (!usb_ioctl(USB_GET_DEVICE_INFO, id, setting, sizeof(USB_W->info)) ||
            (settings > 1 && !usb_ioctl(USB_SET_ALTERNATE, id, setting << 24, 0)) || info[0x39] != USB_MASS_STORAGE ||
            info[0x3A] != USB_SCSI || info[0x3B] != USB_BULK_ONLY)
        {
            continue;
        }
        s_usb_interface = info[0x36];
        s_usb_in = s_usb_out = 0;
        for (unsigned int i = 0; i < info[0x38] && i < 16; ++i)
        {
            const unsigned char address = info[0x40 + 8 * i + 2], bulk = (info[0x40 + 8 * i + 3] & 3) == 2;
            s_usb_in = bulk && address & USB_IN && !s_usb_in ? address : s_usb_in;
            s_usb_out = bulk && !(address & USB_IN) && !s_usb_out ? address : s_usb_out;
        }
        if (s_usb_in && s_usb_out)
        {
            s_usb.vendor = info[0x1C] << 8 | info[0x1D];
            s_usb.product = info[0x1E] << 8 | info[0x1F];
            return 1;
        }
    }
    usb_ioctl(USB_SUSPEND_RESUME, id, 0, 0);
    return 0;
}

// A unit that answers Test Unit Ready and Inquiry, as Deluxe tries it, and longer while it spins up
static inline _Bool usb_find_unit(void)
{
    const unsigned int units = usb_units();
    for (s_usb_lun = 0; s_usb_lun < units; ++s_usb_lun)
    {
        const unsigned int start = ios_ticks();
        for (unsigned int attempt = 0;; ++attempt)
        {
            if (usb_unit_ready())
            {
                return 1;
            }
            // Request Sense clears a unit attention
            s_usb.sense = usb_scsi_6(SCSI_REQUEST_SENSE, 18, 18) ? USB_W->answer[2] & 0xF : s_usb.sense;
            const _Bool waiting = s_usb.sense == SCSI_NOT_READY || s_usb.sense == SCSI_UNIT_ATTENTION;
            if (attempt + 1 >= USB_TRIES &&
                (!waiting || ios_ticks() - start > IOS_BUS_CLOCK / 4000 * USB_READY_WAIT))
            {
                break;
            }
            ios_pause(attempt < USB_TRIES ? attempt * 10 : 100);
        }
    }
    return 0;
}

// False without a drive; s_usb says why
static inline _Bool usb_open(void)
{
    UsbWork* const w = USB_W;
    if (s_usb_open)
    {
        return 1;
    }
    if (!usb_list())
    {
        return 0;
    }
    // Wait for the first answer, and right after the Homebrew Channel reloaded IOS for a drive still on its way; only
    // boot.dol parks the request
    const unsigned int start = ios_ticks();
    while (!s_usb_waited && !w->listed && s_ios_parked == &w->change &&
           ios_ticks() - start < IOS_BUS_CLOCK / 4000 * USB_LIST_WAIT)
    {
        ios_pause(50);
        usb_list();
    }
    s_usb_waited = 1;
    s_usb = (UsbState){USB_NOTHING, w->listed, 0, 0, 0, 0, 0, 0};
    for (int i = 0; i < w->listed; ++i)
    {
        if (!s_usb.vendor)
        {
            s_usb.vendor = w->list[12 * i + 4] << 8 | w->list[12 * i + 5];
            s_usb.product = w->list[12 * i + 6] << 8 | w->list[12 * i + 7];
        }
        if (!usb_take(w->list + 12 * i))
        {
            s_usb.state = s_usb.state == USB_NOTHING ? USB_NO_DRIVE : s_usb.state;
            continue;
        }
        s_usb.state = USB_NO_ANSWER;
        static const unsigned char capacity[10] = {SCSI_READ_CAPACITY};
        if (usb_find_unit() && usb_scsi(0, capacity, sizeof(capacity), w->answer, 8))
        {
            s_usb.blocks = usb_big(w->answer) + 1;
            s_usb.block_size = usb_big(w->answer + 4);
            s_usb.state = s_usb.block_size == USB_SECTOR ? USB_READY : USB_BIG_SECTORS;
            if (s_usb.state == USB_READY)
            {
                s_usb_open = 1;
                return 1;
            }
        }
        usb_ioctl(USB_SUSPEND_RESUME, s_usb_id, 0, 0);
    }
    return 0;
}

// Puts the drive to sleep. Test Unit Ready and Inquiry first, as Deluxe found some drives hang on the next open's
// Test Unit Ready otherwise. The descriptor stays open for the next program.
static inline void usb_close(void)
{
    if (s_usb_open)
    {
        usb_unit_ready();
        usb_ioctl(USB_SUSPEND_RESUME, s_usb_id, 0, 0);
        s_usb_open = 0;
    }
}

static inline _Bool usb_command(const _Bool write, const unsigned int sector, const unsigned int count,
                                unsigned char* const at)
{
    const unsigned char command[10] = {write ? SCSI_WRITE : SCSI_READ, 0, sector >> 24, sector >> 16, sector >> 8,
                                       sector, 0, count >> 8, count, 0};
    for (unsigned int attempt = 0; attempt < USB_TRIES; ++attempt)
    {
        if (usb_scsi(write, command, sizeof(command), at, count * USB_SECTOR))
        {
            return 1;
        }
        ios_pause(attempt * 10);
    }
    return 0;
}

// Reads or writes count sectors at at, straight if it's 32-byte aligned in MEM2, else through USB_BOUNCE
static inline _Bool usb_blocks(const _Bool write, unsigned int sector, unsigned int count, unsigned char* at)
{
    while (count)
    {
        const _Bool direct = (unsigned int)at >> 28 == 9 && !((unsigned int)at & 31);
        const unsigned int most = direct ? USB_MOST : USB_BOUNCE_SIZE / USB_SECTOR, now = count < most ? count : most;
        if (!direct && write)
        {
            __builtin_memcpy(USB_BOUNCE, at, now * USB_SECTOR);
        }
        if (!usb_command(write, sector, now, direct ? at : USB_BOUNCE))
        {
            return 0;
        }
        if (!direct && !write)
        {
            __builtin_memcpy(at, USB_BOUNCE, now * USB_SECTOR);
        }
        sector += now;
        count -= now;
        at += now * USB_SECTOR;
    }
    return 1;
}

static inline _Bool usb_read(const unsigned int sector, const unsigned int count, unsigned char* const to)
{
    return s_usb_open && usb_blocks(0, sector, count, to);
}

static inline _Bool usb_write(const unsigned int sector, const unsigned int count, const unsigned char* const from)
{
    return s_usb_open && usb_blocks(1, sector, count, (unsigned char*)from);
}

// Synchronize Cache; many sticks refuse it, which is fine
static inline void usb_sync(void)
{
    static const unsigned char command[10] = {SCSI_SYNC};
    if (s_usb_open)
    {
        usb_scsi(0, command, sizeof(command), 0, 0);
    }
}

// Whether IOS saw a device come or go since the list
static inline _Bool usb_changed(void)
{
    return USB_W->magic == USB_MAGIC && USB_W->parked && s_ios_parked == &USB_W->change && ios_answered();
}

// For boot.dol, before anything: a USB_WORK from before the Homebrew Channel reloaded IOS is no good
static inline void usb_forget(void)
{
    USB_W->magic = 0;
    ios_flush(&USB_W->magic, sizeof(USB_W->magic));
}

// For boot.dol, before the game: USB_WORK into memory for it
static inline void usb_hand_over(void)
{
    ios_flush(USB_W, sizeof(UsbWork));
}

#endif
