/* Everything read here is untrusted: the card may be damaged, or made to do harm. */
#include "fs/partition.h"

#include <inttypes.h>
#include <stdio.h>
#include <string.h>

#define MAX_GPT_ENTRIES 128
#define MAX_LOGICAL 32

/* In sector 0, and in the one before each logical partition. */
#define MBR_TABLE 446
#define MBR_ENTRY_SIZE 16
#define MBR_TYPE 4
#define MBR_FIRST 8
#define MBR_COUNT 12
#define TYPE_GPT 0xee

#define GPT_TABLE 72 /* in the header: where the entries start, how many, and their size */
#define GPT_ENTRIES 80
#define GPT_ENTRY_SIZE 84
#define GPT_FIRST 32 /* in an entry, after two GUIDs; the first one is its type */
#define GPT_LAST 40

typedef struct {
    Sectors *sectors;
    Partition *found;
    unsigned partitions; /* so far, the found one too */
    bool is_found;
} Search;

static uint16_t get16(const uint8_t *at)
{
    return (uint16_t)(at[0] | at[1] << 8);
}

static uint32_t get32(const uint8_t *at)
{
    return get16(at) | (uint32_t)get16(at + 2) << 16;
}

static uint64_t get64(const uint8_t *at)
{
    return get32(at) | (uint64_t)get32(at + 4) << 32;
}

static bool has_signature(const uint8_t *sector)
{
    return get16(sector + 510) == 0xaa55;
}

static bool is_power_of_2(uint32_t n)
{
    return n != 0 && (n & (n - 1)) == 0;
}

/* Is this the first sector of FAT or exFAT? Never true where FatFs (check_fs) says no: it would
 * then take the sector for a partition table. */
static bool has_files(const uint8_t *sector)
{
    if (!has_signature(sector))
        return false;
    if (memcmp(sector, "\xeb\x76\x90" "EXFAT   ", 11) == 0)
        return true;
    if (sector[0] != 0xeb && sector[0] != 0xe9)
        return false;
    if (memcmp(sector + 82, "FAT32   ", 8) == 0)
        return true;
    /* FAT12 and FAT16 have no reliable name, only values that must make sense. */
    return get16(sector + 11) == SECTOR_SIZE && is_power_of_2(sector[13]) /* cluster */ &&
           get16(sector + 14) != 0 /* reserved sectors */ &&
           (sector[16] == 1 || sector[16] == 2) /* tables */ &&
           get16(sector + 17) != 0 /* entries in the main folder */ &&
           (get16(sector + 19) >= 64 || get32(sector + 32) >= 0x10000) /* sectors */ &&
           get16(sector + 22) != 0 /* sectors of a table */;
}

static Error read_sector(Search *s, uint64_t sector, uint8_t *to)
{
    Error e = sector < s->sectors->count ? s->sectors->read(s->sectors, sector, 1, to)
                                         : ERROR_NOT_SUPPORTED;

    if (e == ERROR_NOT_SUPPORTED)
        snprintf(s->found->problem, sizeof s->found->problem,
                 "the partition table points past the end of the card");
    else if (e != OK)
        snprintf(s->found->problem, sizeof s->found->problem, "cannot read sector %" PRIu64 ": %s",
                 sector, error_text(e));
    return e;
}

/* Counts one partition, and looks into it if none was found yet. */
static Error add_partition(Search *s, uint64_t first, uint64_t count)
{
    uint8_t sector[SECTOR_SIZE];
    Error e;

    s->partitions++;
    if (s->is_found)
        return OK;
    if (first == 0 || count == 0 || first >= s->sectors->count ||
        count > s->sectors->count - first) {
        snprintf(s->found->problem, sizeof s->found->problem,
                 "partition %u isn't inside the card", s->partitions);
        return OK;
    }
    e = read_sector(s, first, sector);
    if (e == OK && has_files(sector)) {
        s->is_found = true;
        s->found->first = first;
        s->found->count = count;
    }
    return e;
}

/* The logical partitions: a chain of sectors, each with a table of one partition and the place of
 * the next sector. */
static Error search_logical(Search *s, uint64_t start)
{
    uint64_t seen[MAX_LOGICAL];
    uint64_t at = start;

    for (unsigned n = 0; n < MAX_LOGICAL; n++) {
        uint8_t sector[SECTOR_SIZE];
        const uint8_t *entry = sector + MBR_TABLE, *next = entry + MBR_ENTRY_SIZE;
        Error e;

        for (unsigned i = 0; i < n; i++)
            if (seen[i] == at)
                return OK;
        seen[n] = at;
        e = read_sector(s, at, sector);
        if (e != OK)
            return e;
        if (!has_signature(sector))
            return OK;
        if (entry[MBR_TYPE] != 0) {
            e = add_partition(s, at + get32(entry + MBR_FIRST), get32(entry + MBR_COUNT));
            if (e != OK)
                return e;
        }
        if (next[MBR_TYPE] == 0 || get32(next + MBR_FIRST) == 0)
            return OK;
        at = start + get32(next + MBR_FIRST);
    }
    return OK;
}

static bool is_extended(uint8_t type)
{
    return type == 0x05 || type == 0x0f || type == 0x85;
}

static Error search_mbr(Search *s, const uint8_t *mbr)
{
    Error e = OK;

    for (unsigned i = 0; i < 4 && e == OK; i++) {
        const uint8_t *entry = mbr + MBR_TABLE + i * MBR_ENTRY_SIZE;

        if (entry[MBR_TYPE] != 0 && !is_extended(entry[MBR_TYPE]))
            e = add_partition(s, get32(entry + MBR_FIRST), get32(entry + MBR_COUNT));
    }
    for (unsigned i = 0; i < 4 && e == OK; i++) {
        const uint8_t *entry = mbr + MBR_TABLE + i * MBR_ENTRY_SIZE;

        if (is_extended(entry[MBR_TYPE]))
            e = search_logical(s, get32(entry + MBR_FIRST));
    }
    return e;
}

static bool is_gpt(const uint8_t *mbr)
{
    for (unsigned i = 0; i < 4; i++)
        if (mbr[MBR_TABLE + i * MBR_ENTRY_SIZE + MBR_TYPE] == TYPE_GPT)
            return true;
    return false;
}

static Error search_gpt(Search *s)
{
    static const uint8_t unused[16];
    uint8_t sector[SECTOR_SIZE];
    uint64_t table;
    uint32_t entries, entry_size;
    Error e = read_sector(s, 1, sector);

    if (e != OK)
        return e;
    table = get64(sector + GPT_TABLE);
    entries = get32(sector + GPT_ENTRIES);
    entry_size = get32(sector + GPT_ENTRY_SIZE);
    if (memcmp(sector, "EFI PART", 8) != 0 || table >= s->sectors->count ||
        !is_power_of_2(entry_size) || entry_size < 128 || entry_size > 4096) {
        snprintf(s->found->problem, sizeof s->found->problem, "the GPT partition table is damaged");
        return ERROR_NOT_SUPPORTED;
    }
    if (entries > MAX_GPT_ENTRIES)
        entries = MAX_GPT_ENTRIES;
    for (uint32_t i = 0; i < entries; i++) {
        const uint8_t *entry = sector + i * entry_size % SECTOR_SIZE;

        if (entry == sector) {
            e = read_sector(s, table + i * entry_size / SECTOR_SIZE, sector);
            if (e != OK)
                return e;
        }
        if (memcmp(entry, unused, sizeof unused) != 0) {
            uint64_t first = get64(entry + GPT_FIRST), last = get64(entry + GPT_LAST);

            e = add_partition(s, first, last >= first ? last - first + 1 : 0);
            if (e != OK)
                return e;
        }
    }
    return OK;
}

Error partition_find(Sectors *sectors, Partition *found)
{
    Search s = { .sectors = sectors, .found = found };
    uint8_t sector[SECTOR_SIZE];
    Error e;

    memset(found, 0, sizeof *found);
    e = read_sector(&s, 0, sector);
    if (e != OK)
        return e;
    if (has_files(sector)) {
        found->count = sectors->count;
        return OK;
    }
    if (!has_signature(sector)) {
        snprintf(found->problem, sizeof found->problem, "no FAT, exFAT or partition table");
        return ERROR_NOT_SUPPORTED;
    }
    e = is_gpt(sector) ? search_gpt(&s) : search_mbr(&s, sector);
    if (s.is_found) { /* whatever is wrong after it */
        found->others = s.partitions - 1;
        found->problem[0] = '\0';
        return OK;
    }
    found->others = s.partitions;
    if (e == OK && !found->problem[0])
        snprintf(found->problem, sizeof found->problem, "none of its %u partitions has FAT or exFAT",
                 s.partitions);
    return e == OK ? ERROR_NOT_SUPPORTED : e;
}
