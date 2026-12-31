/* Never include devices/disk.h here: it has functions with the same names as FatFs's. */
#include "format-card.h"

#include <limits.h>
#include <stdbool.h>

#include "format-fatfs.h"

#define MOST_FAT32 67108864u /* sectors: 32 GB */
/* Where files start, in sectors: 4 MB, and 16 MB, the most that f_mkfs takes. */
#define ALIGN_FAT32 8192
#define ALIGN_EXFAT 32768
/* Old partition tables: up to where f_mkfs starts the partition, and GPT's copy at the end. */
#define TABLES_END 63
#define GPT_COPY 33

typedef struct {
    Sectors *card;
    uint32_t serial_number;
    bool started; /* writing */
    Error error;  /* the first one; nothing is written after it */
} Formatting;

/* FatFs passes only the number of a drive to the functions below. */
static Formatting *now;

static bool keep(Error e)
{
    if (now->error == OK)
        now->error = e;
    return now->error == OK;
}

static bool flush(void)
{
    return now->error == OK && keep(now->card->flush(now->card));
}

static bool write_sectors(uint64_t sector, uint32_t count, const void *from)
{
    return now->error == OK && keep(now->card->write(now->card, sector, count, from));
}

static bool clear(uint64_t first, uint64_t end)
{
    static const _Alignas(8) uint8_t zeros[SECTOR_SIZE];

    while (first < end && write_sectors(first, 1, zeros))
        first++;
    return now->error == OK;
}

/* The first sector goes before all else, so that a card pulled out halfway has no format. */
static bool clear_old_tables(void)
{
    uint64_t count = now->card->count;

    return clear(0, 1) && flush() && clear(1, TABLES_END) && clear(count - GPT_COPY, count);
}

DSTATUS disk_initialize(BYTE drive)
{
    (void)drive;
    return 0;
}

DSTATUS disk_status(BYTE drive)
{
    (void)drive;
    return 0;
}

DRESULT disk_read(BYTE drive, BYTE *to, LBA_t sector, UINT count)
{
    (void)drive;
    return keep(now->card->read(now->card, sector, count, to)) ? RES_OK : RES_ERROR;
}

/* The errors are kept because f_mkfs ignores those of three of its writes. */
DRESULT disk_write(BYTE drive, const BYTE *from, LBA_t sector, UINT count)
{
    (void)drive;
    if (!now->started) { /* only now: before its first write, f_mkfs may still refuse the card */
        now->started = true;
        clear_old_tables();
    }
    if (sector == 0) /* the new partition table, the last write: all the rest must be there */
        flush();
    return write_sectors(sector, count, from) ? RES_OK : RES_ERROR;
}

DRESULT disk_ioctl(BYTE drive, BYTE command, void *argument)
{
    (void)drive;
    switch (command) {
    case GET_SECTOR_COUNT:
        *(LBA_t *)argument = (LBA_t)now->card->count;
        return RES_OK;
    case CTRL_SYNC:
        return flush() ? RES_OK : RES_ERROR;
    default:
        return RES_PARERR;
    }
}

/* f_mkfs uses the date only to make the serial number. */
DWORD get_fattime(void)
{
    return now->serial_number;
}

CardFormat format_for_size(uint64_t sectors)
{
    return sectors > MOST_FAT32 ? FORMAT_EXFAT : FORMAT_FAT32;
}

Error format_card(Sectors *card, CardFormat format, uint32_t serial_number, void *work,
                  size_t work_size)
{
    Formatting formatting = { .card = card, .serial_number = serial_number };
    bool is_exfat =
        (format == FORMAT_BY_SIZE ? format_for_size(card->count) : format) == FORMAT_EXFAT;
    MKFS_PARM options = { .fmt = is_exfat ? FM_EXFAT : FM_FAT32, .n_fat = 2,
                          .align = is_exfat ? ALIGN_EXFAT : ALIGN_FAT32 };
    FRESULT result;

    if (card->read_only)
        return ERROR_FILE_READ_ONLY;
    if (card->count > UINT32_MAX)
        return ERROR_NOT_SUPPORTED;
    if (!work || work_size < SECTOR_SIZE) /* without work, f_mkfs would allocate it */
        return ERROR_BAD_REQUEST;
    now = &formatting;
    result = f_mkfs("", &options, work, work_size > UINT_MAX ? UINT_MAX : (UINT)work_size);
    now = NULL;
    if (formatting.error != OK)
        return formatting.error;
    return result == FR_OK ? OK
         : result == FR_MKFS_ABORTED ? ERROR_NOT_SUPPORTED : ERROR_BAD_REQUEST;
}
