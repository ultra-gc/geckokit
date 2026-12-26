// A disc read that doesn't come from the drive, for a game's DVD hooks: the SDK's command block, filled in as
// DVDReadAbsAsyncPrio would and finished as the drive's interrupt would. The game decides when to read.

#ifndef GECKOKIT_DVD_H
#define GECKOKIT_DVD_H

typedef struct DVDCommandBlock DVDCommandBlock;
typedef void (*DVDCallback)(int result, DVDCommandBlock* block);
struct DVDCommandBlock                  // the SDK's
{
    DVDCommandBlock *next, *prev;
    unsigned int command;
    int state;                          // DVD_DONE, DVD_BUSY or DVD_FAILED
    unsigned int offset, length;
    void* address;
    unsigned int now, transferred;
    void* id;
    DVDCallback callback;
    void* user;
};

#define DVD_READ 1                      // the command DVDReadAbsAsyncPrio puts in
#define DVD_DONE 0
#define DVD_BUSY 1
#define DVD_FAILED -1

// The block as DVDReadAbsAsyncPrio leaves it, busy until dvd_end
static inline void dvd_begin(DVDCommandBlock* const block, void* const to, const int size, const int offset,
                             const DVDCallback callback)
{
    block->command = DVD_READ;
    block->address = to;
    block->length = size;
    block->offset = offset;
    block->callback = callback;
    block->transferred = 0;
    block->state = DVD_BUSY;
}

// The read done, or failed, and its callback told
static inline void dvd_end(DVDCommandBlock* const block, const _Bool read)
{
    block->transferred = read ? block->length : 0;
    block->state = read ? DVD_DONE : DVD_FAILED;
    if (block->callback)
    {
        block->callback(read ? (int)block->length : -1, block);
    }
}

#endif
