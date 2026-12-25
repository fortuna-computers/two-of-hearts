#include "table.h"

#include <stdio.h>
#include <string.h>

#include "esp_heap_caps.h"
#include "esp_rom_crc.h"

// Followed by a copy of its first TABLE_PIECE bytes, so that no piece has to be split at the end.
static uint8_t *table;

bool table_make(void)
{
    table = heap_caps_malloc(TABLE_SIZE + TABLE_PIECE, MALLOC_CAP_SPIRAM);
    if (table == NULL) {
        printf("FAILED: no memory for the table\n");
        return false;
    }
    uint32_t noise = 1;
    for (size_t i = 0; i < TABLE_SIZE; i++) {
        if (i % 4 == 0) {
            noise ^= noise << 13;
            noise ^= noise >> 17;
            noise ^= noise << 5;
        }
        table[i] = noise >> (i % 4 * 8);
    }
    memcpy(table + TABLE_SIZE, table, TABLE_PIECE);
    return true;
}

uint32_t table_crc(void)
{
    return esp_rom_crc32_le(0, table, TABLE_SIZE);
}

const uint8_t *table_at(uint64_t position)
{
    return table + position % TABLE_SIZE;
}

size_t table_wrong(uint64_t position, const uint8_t *data, size_t size)
{
    const uint8_t *right = table_at(position);
    if (memcmp(data, right, size) == 0)
        return 0;
    size_t wrong = 0;
    for (size_t i = 0; i < size; i++)
        wrong += data[i] != right[i];
    return wrong;
}
