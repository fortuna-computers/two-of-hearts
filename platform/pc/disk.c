/* The emulator's SD card: a file with the card's sectors. The file's path is the slot, so moving
 * the file away takes the card out, and a file that comes to that path is a card put in. */
#include "devices/disk.h"

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <unistd.h>

#include "log.h"
#include "pc.h"
#include "platform.h"

#define SECTOR_SIZE 512

static const char *slot; /* the path; NULL: no card can ever be put in */

/* Covers all below. Never held during device_add and device_remove: the module may read inside
 * its added_event. */
static Lock card_lock;
static int file = -1; /* the card that is in, or -1 */
static dev_t file_device;
static ino_t file_inode;
static uint64_t sectors; /* 0 without a card */
static bool read_only;
static bool running; /* from start to stop */
static Device *device; /* NULL also between opening the card and announcing it */

/* The driver_data of the present card's device. A call on an older device, which may still be
 * running after its card was swapped, has another number. */
static uintptr_t card_number;

/* Why the file in the slot was last refused, so that check doesn't repeat it every second. */
static char last_refusal[80];

/* ---- The file. All with the lock held ---- */

typedef enum {
    CARD_IN,
    CARD_MISSING,
    CARD_REFUSED,
} CardState;

static void close_card(void)
{
    if (file >= 0)
        close(file);
    file = -1;
    sectors = 0;
    read_only = false;
}

/* Why this open file can't be a card, or NULL if it can. */
static const char *examine(int fd, struct stat *s)
{
    if (fstat(fd, s) < 0)
        return strerror(errno);
    if (!S_ISREG(s->st_mode))
        return "not an ordinary file";
    if (s->st_size == 0)
        return "the file is empty";
    if (s->st_size % SECTOR_SIZE != 0)
        return "its size is not a multiple of 512 bytes";
    /* It lasts as long as the file is open, however the emulator ends. */
    if (flock(fd, LOCK_EX | LOCK_NB) < 0)
        return errno == EWOULDBLOCK ? "already in use by another emulator" : strerror(errno);
    return NULL;
}

/* Opens the file in the slot. Only CARD_REFUSED sets the reason. */
static CardState open_card(const char **reason)
{
    struct stat s;
    bool only_read = false;

    if (!slot)
        return CARD_MISSING;
    /* O_NONBLOCK: opening a FIFO would wait for whoever writes to it. */
    int fd = open(slot, O_RDWR | O_CLOEXEC | O_NONBLOCK);
    if (fd < 0 && (errno == EACCES || errno == EROFS)) {
        only_read = true;
        fd = open(slot, O_RDONLY | O_CLOEXEC | O_NONBLOCK);
    }
    if (fd < 0) {
        if (errno == ENOENT)
            return CARD_MISSING;
        *reason = strerror(errno);
        return CARD_REFUSED;
    }
    *reason = examine(fd, &s);
    if (*reason) {
        close(fd);
        return CARD_REFUSED;
    }
    file = fd;
    file_device = s.st_dev;
    file_inode = s.st_ino;
    sectors = (uint64_t)s.st_size / SECTOR_SIZE;
    read_only = only_read;
    return CARD_IN;
}

/* Whether the open file is still the one in the slot. While it is open, Linux gives its inode to
 * no other file. */
static bool still_in_slot(void)
{
    struct stat s;

    return stat(slot, &s) == 0 && s.st_dev == file_device && s.st_ino == file_inode;
}

static const char *file_name(void)
{
    const char *slash = strrchr(slot, '/');

    return slash ? slash + 1 : slot;
}

/* Of the open file. */
static void fill_info(DiskInfo *info)
{
    *info = (DiskInfo){ .sector_size = SECTOR_SIZE, .sectors = sectors,
                        .read_only = read_only, .maker = "PC" };
    snprintf(info->name, sizeof info->name, "%s", file_name());
    snprintf(info->serial_number, sizeof info->serial_number, "%llx",
             (unsigned long long)file_inode);
}

/* ---- The card comes and goes. Without the lock ---- */

void disk_init(const char *path)
{
    const char *reason = NULL;

    lock_init(&card_lock);
    lock(&card_lock);
    close_card();
    slot = path;
    last_refusal[0] = '\0';
    CardState state = open_card(&reason);
    unlock(&card_lock);

    if (state == CARD_REFUSED) {
        fprintf(stderr, "cannot use %s as the SD card: %s\n", path, reason);
        exit(1);
    }
    if (state == CARD_MISSING && path)
        log_error("sd", "%s doesn't exist: the slot is empty", path);
}

/* Announces the card in the slot, if there is one that wasn't announced yet. */
static Error add_card(void)
{
    const char *reason = "";
    char name[sizeof(((Device *)0)->name)];

    lock(&card_lock);
    if (device) {
        unlock(&card_lock);
        return OK;
    }
    if (file < 0) {
        CardState state = open_card(&reason);

        if (state == CARD_REFUSED && strcmp(reason, last_refusal) != 0)
            log_error("sd", "cannot use %s: %s", slot, reason);
        snprintf(last_refusal, sizeof last_refusal, "%s", state == CARD_REFUSED ? reason : "");
        if (state != CARD_IN) {
            unlock(&card_lock);
            return OK;
        }
    }
    uintptr_t number = ++card_number;
    unlock(&card_lock);

    snprintf(name, sizeof name, "PC card %s", file_name());
    Device *d = device_add(&disk_driver.common, name, (void *)number);

    lock(&card_lock);
    device = d;
    if (!d)
        close_card();
    unlock(&card_lock);
    return d ? OK : ERROR_NO_MEMORY;
}

static Error start(void)
{
    lock(&card_lock);
    running = true;
    unlock(&card_lock);
    return add_card();
}

static void stop(void)
{
    lock(&card_lock);
    running = false;
    close_card();
    device = NULL; /* the kernel removes it */
    unlock(&card_lock);
}

static Error check(void)
{
    Device *removed = NULL;

    lock(&card_lock);
    if (device && !still_in_slot()) {
        close_card();
        removed = device;
        device = NULL;
    }
    unlock(&card_lock);

    if (removed)
        device_remove(removed);
    return add_card();
}

/* ---- Sectors ---- */

/* With the lock held, as the next ones. */
static bool is_present(const Device *d)
{
    return file >= 0 && (uintptr_t)d->driver_data == card_number;
}

static Error check_range(uint64_t sector, uint32_t count)
{
    if (!still_in_slot())
        return ERROR_NO_ANSWER; /* as a card pulled out of the board */
    if (count > sectors || sector > sectors - count)
        return ERROR_BAD_REQUEST;
    return OK;
}

/* Reads or writes a range that check_range accepted. After ERROR_DISK_DAMAGED, *failed is the
 * sector and *why the reason. No log, since the crash calls use it too. */
static Error transfer(bool writing, uint64_t sector, uint32_t count, void *data,
                      uint64_t *failed, const char **why)
{
    size_t size = (size_t)count * SECTOR_SIZE, done = 0;

    while (done < size) {
        uint8_t *at = (uint8_t *)data + done;
        off_t position = (off_t)(sector * SECTOR_SIZE + done);
        ssize_t moved = writing ? pwrite(file, at, size - done, position)
                                : pread(file, at, size - done, position);

        if (moved > 0) {
            done += (size_t)moved;
        } else if (moved == 0 || errno != EINTR) {
            *failed = (uint64_t)position / SECTOR_SIZE;
            *why = moved < 0 ? strerror(errno) : "the file was cut";
            return ERROR_DISK_DAMAGED;
        }
    }
    return OK;
}

static Error read_sectors(Device *d, uint64_t sector, uint32_t count, void *to)
{
    uint64_t failed;
    const char *why;

    lock(&card_lock);
    Error e = is_present(d) ? check_range(sector, count) : ERROR_GONE;
    if (e == OK) {
        e = transfer(false, sector, count, to, &failed, &why);
        if (e != OK)
            log_error("sd", "cannot read sector %llu: %s", (unsigned long long)failed, why);
    }
    unlock(&card_lock);
    return e;
}

static Error check_write(uint64_t sector, uint32_t count)
{
    return read_only ? ERROR_NOT_SUPPORTED : check_range(sector, count);
}

static Error write_sectors(Device *d, uint64_t sector, uint32_t count, const void *from)
{
    uint64_t failed;
    const char *why;

    lock(&card_lock);
    Error e = is_present(d) ? check_write(sector, count) : ERROR_GONE;
    if (e == OK) {
        e = transfer(true, sector, count, (void *)from, &failed, &why);
        if (e != OK)
            log_error("sd", "cannot write sector %llu: %s", (unsigned long long)failed, why);
    }
    unlock(&card_lock);
    return e;
}

static Error flush(Device *d)
{
    Error e = OK;

    lock(&card_lock);
    if (!is_present(d)) {
        e = ERROR_GONE;
    } else if (!still_in_slot()) {
        e = ERROR_NO_ANSWER;
    } else if (!read_only && fdatasync(file) < 0) {
        log_error("sd", "cannot flush: %s", strerror(errno));
        e = ERROR_DISK_DAMAGED;
    }
    unlock(&card_lock);
    return e;
}

static Error describe(Device *d, DiskInfo *info)
{
    lock(&card_lock);
    bool present = is_present(d);
    if (present)
        fill_info(info);
    unlock(&card_lock);
    return present ? OK : ERROR_GONE;
}

/* ---- After a kernel crash. Without the lock, which a thread that will never run again may
 * hold ---- */

static Error crash_describe(DiskInfo *info)
{
    const char *reason;

    if (!running)
        return ERROR_GONE;
    /* In this order: flock refuses a second opening, also by the same process. */
    close_card();
    if (open_card(&reason) != CARD_IN)
        return ERROR_GONE;
    fill_info(info);
    return OK;
}

/* Opens the card if it isn't open. */
static bool crash_card_in(void)
{
    const char *reason;

    return running && (file >= 0 || open_card(&reason) == CARD_IN);
}

static Error crash_read(uint64_t sector, uint32_t count, void *to)
{
    uint64_t failed;
    const char *why;

    if (!crash_card_in())
        return ERROR_GONE;
    Error e = check_range(sector, count);
    return e == OK ? transfer(false, sector, count, to, &failed, &why) : e;
}

/* No fdatasync: what Linux has survives the end of the emulator, and waiting for the PC's disk
 * would make each write slow. */
static Error crash_write(uint64_t sector, uint32_t count, const void *from)
{
    uint64_t failed;
    const char *why;

    if (!crash_card_in())
        return ERROR_GONE;
    Error e = check_write(sector, count);
    return e == OK ? transfer(true, sector, count, (void *)from, &failed, &why) : e;
}

static const Value values[] = {
    { "sectors", VALUE_UNSIGNED64, .where = &sectors, .help = "of 512 bytes; 0 without a card" },
    { "read_only", VALUE_BOOL, .where = &read_only },
    { 0 },
};

DiskDriver disk_driver = {
    .common = { .part = { .name = "sd", .lock = &card_lock, .values = values },
                .type = "disk", .start = start, .stop = stop },
    .describe = describe,
    .read = read_sectors,
    .write = write_sectors,
    .flush = flush,
    .check = check,
    .crash_disk_describe = crash_describe,
    .crash_disk_read = crash_read,
    .crash_disk_write = crash_write,
};
