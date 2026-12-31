/* "format": asks, ends the OS, writes an empty file system on the card, and restarts the computer.
 * What it uses also works after a kernel crash. The formatting itself is in format-card.c. */
#include <inttypes.h>
#include <stdio.h>
#include <string.h>

#include "database.h"
#include "devices/disk.h"
#include "format-card.h"
#include "internal.h"
#include "part.h"
#include "platform.h"

#define CARD "sd" /* the only slot */
#define SECTORS_IN_MB 2048
#define SECTORS_IN_GB (1024 * SECTORS_IN_MB)

/* From the command to its end. */
static struct {
    const DiskDriver *driver;
    DiskInfo info; /* of the card that the question was about */
    CardFormat format;
    uint64_t total; /* the sectors to write */
} formatting;

static const char *format_name(void)
{
    return formatting.format == FORMAT_EXFAT ? "exFAT" : "FAT32";
}

/* ---- The card ---- */

/* The first driver of a disk that works without the OS, or NULL. */
static const DiskDriver *find_driver(void)
{
    for (Part *part = part_next(NULL); part; part = part_next(part)) {
        const Driver *driver = (const Driver *)part; /* if it is one */

        if (part->is_driver && driver->type && strcmp(driver->type, "disk") == 0 &&
            ((const DiskDriver *)driver)->crash_disk_describe)
            return (const DiskDriver *)driver;
    }
    return NULL;
}

static Error read_settings(Database *db, DiskInfo *info)
{
    int64_t size = 0;
    Error e = db_get_text(db, "name", info->name, sizeof info->name, NULL);

    if (e == OK)
        e = db_get_text(db, "maker", info->maker, sizeof info->maker, NULL);
    if (e == OK)
        e = db_get_text(db, "serial_number", info->serial_number, sizeof info->serial_number, NULL);
    if (e == OK)
        e = db_get_int(db, "size", &size);
    if (e == OK)
        e = db_get_bool(db, "read_only", &info->read_only);
    info->sector_size = SECTOR_SIZE;
    info->sectors = (uint64_t)size / SECTOR_SIZE;
    return e;
}

/* These two are false after printing why. */
static bool look_at_card(DiskInfo *info)
{
    ResourceType type;
    Database *db;
    Error e = path_type("/dev/" CARD, &type);

    if (e == ERROR_FILE_NOT_FOUND) {
        kshell_print(COLOR_ERROR, "there is no card in " CARD "\n");
        return false;
    }
    if (e == OK) {
        e = db_open("/dev/" CARD "/settings", OPEN_READ, &db, NULL, OPEN_LIMIT_MS);
        if (e == ERROR_FILE_NOT_FOUND) {
            kshell_print(COLOR_ERROR, CARD " is a folder of the PC\n");
            return false;
        }
    }
    if (e == OK) {
        e = read_settings(db, info);
        db_close(db);
    }
    if (e != OK)
        kshell_print(COLOR_ERROR, CARD ": %s\n", error_text(e));
    return e == OK;
}

static bool look_at_card_crashed(DiskInfo *info)
{
    Error e = formatting.driver->crash_disk_describe(info);

    if (e == ERROR_GONE)
        kshell_print(COLOR_ERROR, "there is no card in " CARD "\n");
    else if (e != OK)
        kshell_print(COLOR_ERROR, CARD ": %s\n", error_text(e));
    return e == OK;
}

static bool is_same_card(const DiskInfo *a, const DiskInfo *b)
{
    return a->sectors == b->sectors && strcmp(a->name, b->name) == 0 &&
           strcmp(a->maker, b->maker) == 0 && strcmp(a->serial_number, b->serial_number) == 0;
}

/* ---- Its sectors, for format_card ---- */

typedef struct {
    Sectors sectors;
    uint64_t written; /* or tried */
    int percent;      /* the one that shows */
} FormatSectors;

/* Static: after a crash little may be left of the stack. The board's card moves 4 KB at a time. */
static _Alignas(8) uint8_t work[4096];

static Error run_format_card(FormatSectors *to)
{
    /* Not the date: the clock takes a lock. */
    return format_card(&to->sectors, formatting.format, (uint32_t)time_now_us(), work, sizeof work);
}

static Error rehearse_read(Sectors *s, uint64_t sector, uint32_t count, void *to)
{
    (void)s;
    (void)sector;
    memset(to, 0, (size_t)count * SECTOR_SIZE);
    return OK;
}

static Error rehearse_write(Sectors *s, uint64_t sector, uint32_t count, const void *from)
{
    (void)sector;
    (void)from;
    ((FormatSectors *)s)->written += count;
    return OK;
}

/* A crash write returns only when the card has saved it. */
static Error flush_nothing(Sectors *s)
{
    (void)s;
    return OK;
}

/* Formats nothing, only to count what will be written, and to know while the OS is alive whether the
 * card is refused. */
static Error rehearse(void)
{
    FormatSectors nothing = { .sectors = { .count = formatting.info.sectors,
                                           .read_only = formatting.info.read_only,
                                           .read = rehearse_read,
                                           .write = rehearse_write,
                                           .flush = flush_nothing } };
    Error e = run_format_card(&nothing);

    formatting.total = nothing.written;
    return e;
}

static Error card_read(Sectors *s, uint64_t sector, uint32_t count, void *to)
{
    (void)s;
    return formatting.driver->crash_disk_read(sector, count, to);
}

static void show_percent(FormatSectors *card)
{
    int percent = (int)(card->written * 100 / formatting.total);
    char text[32];

    if (percent == card->percent)
        return;
    card->percent = percent;
    snprintf(text, sizeof text, "format: %d%%", percent);
    kshell_show_line(text);
}

static Error card_write(Sectors *s, uint64_t sector, uint32_t count, const void *from)
{
    FormatSectors *card = (FormatSectors *)s;

    show_percent(card);
    card->written += count;
    return formatting.driver->crash_disk_write(sector, count, from);
}

/* ---- After the question ---- */

#define RESULT_BYTES 160

/* With the OS ended. What to say goes to text. */
static bool format_now(char text[RESULT_BYTES])
{
    FormatSectors card = { .sectors = { .read = card_read, .write = card_write,
                                        .flush = flush_nothing },
                           .percent = -1 };
    DiskInfo info;
    Error e = formatting.driver->crash_disk_describe(&info);

    if (e == OK && !is_same_card(&info, &formatting.info)) {
        snprintf(text, RESULT_BYTES, "another card is in " CARD " now: nothing was formatted\n");
        return false;
    }
    if (e == OK) {
        card.sectors.count = info.sectors;
        card.sectors.read_only = info.read_only;
        e = run_format_card(&card);
    }
    if (e == OK)
        snprintf(text, RESULT_BYTES, CARD " is formatted, as %s.\n", format_name());
    else if (card.written == 0)
        snprintf(text, RESULT_BYTES, CARD ": %s: nothing was formatted\n", error_text(e));
    else
        snprintf(text, RESULT_BYTES,
                 CARD ": %s. It may be without a format now: format it again\n", error_text(e));
    return e == OK;
}

/* About the card and what will happen. */
static void describe(char text[RESULT_BYTES + sizeof formatting.info.name])
{
    uint64_t sectors = formatting.info.sectors;
    bool in_gb = sectors >= SECTORS_IN_GB;
    uint64_t unit = in_gb ? SECTORS_IN_GB : SECTORS_IN_MB;
    char name[sizeof formatting.info.name];

    path_hide_controls(strcpy(name, formatting.info.name)); /* the original is compared later */
    snprintf(text, RESULT_BYTES + sizeof formatting.info.name,
             CARD " is %s, %" PRIu64 ".%u %s. Everything on it will be lost.\n"
             "It will be %s. All programs end now, and the computer restarts afterwards.\n",
             name, sectors / unit, (unsigned)(sectors % unit * 10 / unit),
             in_gb ? "GB" : "MB", format_name());
}

static char description[RESULT_BYTES + sizeof formatting.info.name];

/* For a person it never returns: a key restarts the computer. */
static void end_and_format(void)
{
    char result[RESULT_BYTES];
    bool new_screen = !part_after_crash();

    kshell_be_alone();
    if (new_screen && !kshell_from_script()) /* it is empty */
        view_print(COLOR_NORMAL, description);
    bool good = format_now(result);
    if (kshell_from_script()) { /* it says itself when to restart */
        kshell_print(good ? COLOR_NORMAL : COLOR_ERROR, "%s", result);
        return;
    }
    kshell_show_line("");
    view_print(good ? COLOR_NORMAL : COLOR_ERROR, result);
    kshell_drop_keys(); /* before the line that asks for one */
    view_print(COLOR_NORMAL, "Press a key in the terminal, or the reset button, to restart.\n");
    kshell_wait_key();
    platform_restart(false);
}

static void ask(void)
{
    if (kshell_confirm_word("Type yes to format: ", "yes"))
        end_and_format();
    else
        kshell_print(COLOR_NORMAL, "nothing was formatted\n");
}

/* ---- The command ---- */

/* False after printing why this card can't be formatted. */
static bool prepare(void)
{
    formatting.driver = find_driver();
    if (!formatting.driver) {
        kshell_print(COLOR_ERROR, "this card can't be formatted here\n");
        return false;
    }
    if (!(part_after_crash() ? look_at_card_crashed : look_at_card)(&formatting.info))
        return false;
    if (formatting.info.read_only) {
        kshell_print(COLOR_ERROR, CARD " is read-only\n");
        return false;
    }
    if (formatting.format == FORMAT_BY_SIZE)
        formatting.format = format_for_size(formatting.info.sectors);
    Error e = rehearse();
    if (e == ERROR_NOT_SUPPORTED)
        kshell_print(COLOR_ERROR, CARD " is too %s for %s\n",
                     formatting.info.sectors > UINT32_MAX ? "large" : "small", format_name());
    else if (e != OK)
        kshell_print(COLOR_ERROR, CARD ": %s\n", error_text(e));
    return e == OK;
}

/* The words after the card. False: not a format. */
static bool read_format(unsigned count, char **words, CardFormat *format)
{
    *format = FORMAT_BY_SIZE;
    if (count == 0)
        return true;
    if (strcmp(words[0], "fat32") == 0)
        *format = FORMAT_FAT32;
    else if (strcmp(words[0], "exfat") == 0)
        *format = FORMAT_EXFAT;
    return count == 1 && *format != FORMAT_BY_SIZE;
}

static void run_format(unsigned count, char **words)
{
    unsigned card = strcmp(words[0], "-y") == 0 ? 1 : 0;

    if (count <= card || !read_format(count - card - 1, words + card + 1, &formatting.format)) {
        kshell_print(COLOR_ERROR, "usage: format [-y] CARD [fat32|exfat]\n");
        return;
    }
    if (strcmp(words[card], CARD) != 0) {
        kshell_print(COLOR_ERROR, "no card can have this name; only " CARD "\n");
        return;
    }
    if (!prepare())
        return;
    if (kshell_from_script() && card == 0) {
        kshell_print(COLOR_ERROR, "format needs -y in a script\n");
        return;
    }
    describe(description);
    if (!kshell_from_script())
        kshell_print(COLOR_NORMAL, "%s", description);
    kshell_then(card ? end_and_format : ask);
}

static const char *complete_format(unsigned count, char **words, unsigned n)
{
    static const char *const formats[] = { "fat32", "exfat" };
    unsigned number = count > 1 && strcmp(words[0], "-y") == 0 ? count - 1 : count;

    if (number == 1)
        return n == 0 ? CARD : NULL;
    return number == 2 && n < 2 ? formats[n] : NULL;
}

const KshellCommand format_commands[] = {
    { "format", "[-y] CARD [fat32|exfat]", "erases a card, and restarts; -y doesn't ask", true,
      run_format, complete_format },
    { 0 },
};
