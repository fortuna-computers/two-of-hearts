#include "block.h"

#include <string.h>

#include "esp_rom_crc.h"

#define MARK 0x32486f54 // "ToH2"

_Static_assert(sizeof(block_t) == BLOCK_SIZE, "the PC expects blocks of this size");

static uint32_t next_noise(uint32_t noise)
{
    noise ^= noise << 13;
    noise ^= noise >> 17;
    noise ^= noise << 5;
    return noise;
}

static uint32_t block_crc(const block_t *block)
{
    return esp_rom_crc32_le(0, (const uint8_t *)block, offsetof(block_t, crc));
}

void block_make(block_t *block, uint32_t number)
{
    block->mark = MARK;
    block->number = number;
    uint32_t noise = number + 1; // xorshift never leaves 0
    for (int i = 0; i < BLOCK_NOISE_WORDS; i++)
        block->noise[i] = noise = next_noise(noise);
    block->crc = block_crc(block);
}

void checker_start(checker_t *checker)
{
    memset(checker, 0, sizeof(*checker));
}

uint8_t *checker_space(checker_t *checker, size_t *size)
{
    *size = sizeof(checker->buffer) - checker->pending;
    return checker->buffer + checker->pending;
}

static void count_good(checker_t *checker, uint32_t number)
{
    if (number < checker->next_number) {
        checker->repeated++;
        return;
    }
    const uint32_t jumped = number - checker->next_number;
    if (jumped > checker->bad_since_good)
        checker->missing += jumped - checker->bad_since_good;
    checker->good++;
    checker->next_number = number + 1;
    checker->bad_since_good = 0;
}

// Returns how many bytes it used: a whole good block, or one byte of something else.
static size_t check_at(checker_t *checker, const uint8_t *bytes)
{
    block_t block; // a copy, because the bytes may not be aligned
    memcpy(&block.mark, bytes, sizeof(block.mark));
    if (block.mark == MARK) {
        memcpy(&block, bytes, sizeof(block));
        if (block.crc == block_crc(&block)) {
            count_good(checker, block.number);
            return BLOCK_SIZE;
        }
        checker->bad_crc++;
        checker->bad_since_good++;
    }
    checker->skipped++;
    return 1;
}

void checker_added(checker_t *checker, size_t size)
{
    checker->pending += size;
    size_t used = 0;
    while (checker->pending - used >= BLOCK_SIZE)
        used += check_at(checker, checker->buffer + used);
    checker->pending -= used;
    memmove(checker->buffer, checker->buffer + used, checker->pending);
}

void checker_finish(checker_t *checker)
{
    checker->skipped += checker->pending;
    checker->pending = 0;
}
