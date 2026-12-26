// IOS requests over IPC in Wii mode, for boot.dol and game code. IOS takes physical addresses. Each request waits for
// its own answer, so with IOS_SLEEPS several threads can each have one with IOS, such as a socket waiting for a packet;
// s_ios_request and the helpers that use it are for one thread at a time. One more request can be parked with IOS,
// which answers it when something happens (a USB device change, usb.h). Without IOS_SLEEPS the waits are polled. With
// it the includer defines ios_wait and ios_pause, which can sleep until IOS's interrupt, and ios_wake, which wakes the
// waiting threads (ios_tell).

#ifndef GECKOKIT_IOS_H
#define GECKOKIT_IOS_H

#ifndef STATE
#define STATE
#endif

#define IPC ((volatile unsigned int*)0xCD000000)    // needs AHBPROT off, which <ahb_access/> gives us
#define IPC_MESSAGE 0                   // the request we send
#define IPC_CONTROL 1
#define IPC_REPLY 2                     // the request IOS answered
#define IPC_SEND 0x01                   // in IPC_CONTROL: X1, a request in IPC_MESSAGE
#define IPC_TAKEN 0x02                  // Y2, IOS took the request; write it back to clear
#define IPC_ANSWERED 0x04               // Y1, reply in IPC_REPLY; write it back to clear
#define IPC_READ 0x08                   // X2, we read the reply
#ifndef IPC_KEEP
#define IPC_KEEP 0                      // in every write to IPC_CONTROL: its interrupt bits, if the includer uses them
#endif
#define IPC_IRQ_FLAG ((volatile unsigned int*)0xCD800030)   // write IPC_IRQ_IPC back to clear
#define IPC_IRQ_MASK ((volatile unsigned int*)0xCD800034)
#define IPC_IRQ_IPC 0x40000000          // Dolphin needs it set even when nothing handles the interrupt
#define IOS_OPEN 1
#define IOS_CLOSE 2
#define IOS_IOCTL 6
#define IOS_IOCTLV 7
#define IOS_WAIT 10                     // seconds before a request times out, enough for a slow card's init or write
#define IOS_FAILED -0x10000             // our result when IOS never answers
#define IOS_NO_DEVICE -6                // from open: no such device, or not ready yet
#define IOS_BUS_CLOCK (*(volatile unsigned int*)0x800000F8)

typedef struct
{
    int command, result, fd;
    unsigned int arguments[5];
    volatile _Bool done;                // IOS answered; ours, in the second cache line, which IOS leaves alone
} __attribute__((aligned(32))) IosRequest;
_Static_assert(sizeof(IosRequest) == 0x40, "IosRequest isn't two cache lines");

typedef struct
{
    unsigned int data, size;            // data is a physical address
} IosVector;

static IosRequest s_ios_request STATE;
static _Bool s_ios_lost STATE;          // a request timed out and IOS may still be working on it
static IosRequest* s_ios_parked STATE;  // sent without waiting for its answer
static _Bool s_ios_parked_done STATE;   // and IOS answered it
static _Bool s_ios_taken STATE;         // an answer was taken that a sleeping thread may be waiting for (ios_tell)
static _Bool s_ios_started STATE;       // ios_start cleared what the previous program left

static inline unsigned int ios_physical(const void* const at)
{
    return (unsigned int)at & 0x3FFFFFFF;
}

// Flushes the data cache for a buffer IOS reads or writes
static inline void ios_flush(const void* const at, const unsigned int size)
{
    for (unsigned int line = (unsigned int)at & ~31; line < (unsigned int)at + size; line += 32)
    {
        __asm__ volatile("dcbf 0,%0" : : "r"(line) : "memory");
    }
    __asm__ volatile("sync" : : : "memory");
}

// IPC_CONTROL is read and written with interrupts off, so a thread can't stop halfway through and leave an answer half
// taken or another thread's request half handed over
static inline unsigned int ios_interrupts_off(void)
{
    unsigned int msr;
    __asm__ volatile("mfmsr %0" : "=r"(msr));
    __asm__ volatile("mtmsr %0" : : "r"(msr & ~0x8000));
    return msr;
}

static inline void ios_interrupts_back(const unsigned int msr)
{
    __asm__ volatile("mtmsr %0" : : "r"(msr));
}

static inline unsigned int ios_ticks(void)
{
    unsigned int ticks;
    __asm__ volatile("mftb %0" : "=r"(ticks));
    return ticks;
}

// Waits until IOS answered request, taking the answers that come meanwhile; false after seconds without, 0 for no limit
static _Bool ios_wait(IosRequest* request, unsigned int seconds);
static void ios_pause(unsigned int milliseconds);
static unsigned int ios_reply(void);

#ifdef IOS_SLEEPS
static void ios_wake(void);
#else
#define ios_wake()

static inline void ios_pause(const unsigned int milliseconds)
{
    for (const unsigned int start = ios_ticks(); ios_ticks() - start < IOS_BUS_CLOCK / 4000 * milliseconds;)
    {
    }
}

static void ios_drain(void);

static inline _Bool ios_wait(IosRequest* const request, const unsigned int seconds)
{
    for (const unsigned int start = ios_ticks(); !request->done;)
    {
        ios_drain();
        if (!request->done && seconds && ios_ticks() - start > IOS_BUS_CLOCK / 4 * seconds)
        {
            return 0;
        }
    }
    return 1;
}
#endif

// Takes IOS's answer; returns the request it answered
static inline unsigned int ios_take(void)
{
    const unsigned int reply = IPC[IPC_REPLY];
    IPC[IPC_CONTROL] = IPC_KEEP | IPC_ANSWERED;
    IPC[IPC_CONTROL] = IPC_KEEP | IPC_READ;
    if (s_ios_parked && reply == ios_physical(s_ios_parked))
    {
        s_ios_parked_done = 1;
    }
    return reply;
}

// Takes IOS's answer and marks the request it answered, which is ours, at its cached address
static inline unsigned int ios_reply(void)
{
    const unsigned int reply = ios_take();
    if (reply)
    {
        ((IosRequest*)(reply | 0x80000000))->done = 1;
        s_ios_taken = 1;
    }
    return reply;
}

// Wakes the threads waiting for IOS once an answer was taken, as it may be one of theirs. Not from ios_reply, since a
// wake can switch threads at once, which mustn't happen while ios_hand waits with X1 set.
static inline void ios_tell(void)
{
    if (s_ios_taken)
    {
        s_ios_taken = 0;
        ios_wake();
    }
}

static inline void ios_drain(void)
{
    while (IPC[IPC_CONTROL] & IPC_ANSWERED)
    {
        ios_reply();
    }
}

// The first time, clears whatever the previous program left pending, without marking requests that aren't ours; after
// that just takes the answers waiting, since other threads may have requests with IOS
static inline void ios_start(void)
{
    const unsigned int msr = ios_interrupts_off();
    if (!s_ios_started)
    {
        if (IPC[IPC_CONTROL] & IPC_TAKEN)
        {
            IPC[IPC_CONTROL] = IPC_KEEP | IPC_TAKEN;
        }
        if (IPC[IPC_CONTROL] & IPC_ANSWERED)
        {
            ios_take();
        }
        *IPC_IRQ_MASK = IPC_IRQ_IPC;
        s_ios_started = 1;
    }
    else
    {
        ios_drain();
    }
    ios_interrupts_back(msr);
    ios_tell();
}

// Hands request to IOS; false if IOS didn't take it. With interrupts off from the first look at IPC_CONTROL until IOS
// took it, which takes microseconds, so no other thread touches IPC_CONTROL meanwhile. IOS takes nothing while an
// answer waits to be read, which may be another request's, nor while the interrupt flag is set (IPC_KEEP sets it), so
// both are cleared while waiting; ios_tell wakes whoever an answer was for afterwards.
static inline _Bool ios_hand(IosRequest* const request)
{
    request->done = 0;
    ios_flush(request, sizeof(*request));
    const unsigned int msr = ios_interrupts_off();
    _Bool taken = !s_ios_lost;
    if (taken)
    {
        ios_drain();
        IPC[IPC_MESSAGE] = ios_physical(request);
        IPC[IPC_CONTROL] = IPC_KEEP | IPC_SEND;
        for (const unsigned int start = ios_ticks(); !(IPC[IPC_CONTROL] & IPC_TAKEN);)
        {
            *IPC_IRQ_FLAG = IPC_IRQ_IPC;
            if (IPC[IPC_CONTROL] & IPC_ANSWERED)
            {
                ios_reply();
            }
            else if (ios_ticks() - start > IOS_BUS_CLOCK / 4 * IOS_WAIT)
            {
                s_ios_lost = 1;
                taken = 0;
                break;
            }
        }
        if (taken)
        {
            IPC[IPC_CONTROL] = IPC_KEEP | IPC_TAKEN;
        }
    }
    ios_interrupts_back(msr);
    ios_tell();
    return taken;
}

// Sends request and returns its result, waiting seconds at most (0 for no limit, which a request on the stack needs).
// The caller flushes its buffers before and after. Once a request times out nothing more is sent, since IOS could still
// write into the next request's buffers.
static inline int ios_call_for(IosRequest* const request, const unsigned int seconds)
{
    if (!ios_hand(request))
    {
        return IOS_FAILED;
    }
    if (!ios_wait(request, seconds))
    {
        s_ios_lost = 1;
        return IOS_FAILED;
    }
    ios_flush(request, sizeof(*request));
    return request->result;
}

static inline int ios_call(IosRequest* const request)
{
    return ios_call_for(request, IOS_WAIT);
}

static inline int ios_send(void)
{
    return ios_call(&s_ios_request);
}

// Sends request without waiting for its answer, which ios_answered tells. It stays in memory IOS may write to.
static inline _Bool ios_park(IosRequest* const request)
{
    s_ios_parked = request;
    s_ios_parked_done = 0;
    return ios_hand(request);
}

// Whether IOS answered the parked request; its answer is in it then
static inline _Bool ios_answered(void)
{
    const unsigned int msr = ios_interrupts_off();
    while (!s_ios_lost && IPC[IPC_CONTROL] & IPC_ANSWERED)
    {
        ios_reply();
    }
    ios_interrupts_back(msr);
    ios_tell();
    if (s_ios_parked_done)
    {
        ios_flush(s_ios_parked, sizeof(*s_ios_parked));
    }
    return s_ios_parked_done;
}

static inline int ios_open(const char* const path)
{
    ios_flush(path, 64);
    s_ios_request = (IosRequest){.command = IOS_OPEN, .arguments = {ios_physical(path)}};
    return ios_send();
}

static inline int ios_close(const int fd)
{
    s_ios_request = (IosRequest){.command = IOS_CLOSE, .fd = fd};
    return ios_send();
}

static inline int ios_ioctl(const int fd, const unsigned int command, const void* const in, const unsigned int in_size,
                            void* const out, const unsigned int out_size)
{
    ios_flush(in, in_size);
    ios_flush(out, out_size);
    s_ios_request = (IosRequest){.command = IOS_IOCTL, .fd = fd,
                                 .arguments = {command, ios_physical(in), in_size, ios_physical(out), out_size}};
    const int result = ios_send();
    ios_flush(out, out_size);
    return result;
}

// vectors: the ones IOS reads, then the ones it writes. The caller flushes all data before, the written data after
static inline int ios_ioctlv(const int fd, const unsigned int command, const unsigned int reads,
                             const unsigned int writes, IosVector* const vectors)
{
    ios_flush(vectors, (reads + writes) * sizeof(IosVector));
    s_ios_request = (IosRequest){.command = IOS_IOCTLV, .fd = fd,
                                 .arguments = {command, reads, writes, ios_physical(vectors)}};
    return ios_send();
}

#endif
