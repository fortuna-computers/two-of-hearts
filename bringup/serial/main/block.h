// The numbered blocks the test sends, and the checker that counts what arrived.
// pc.py has the same two parts, in Python.
#pragma once

#include <stddef.h>
#include <stdint.h>

#define BLOCK_SIZE 256
#define BLOCK_NOISE_WORDS 61

typedef struct {
    uint32_t mark;
    uint32_t number; // from 0
    uint32_t noise[BLOCK_NOISE_WORDS];
    uint32_t crc; // of everything before it
} block_t;

typedef struct {
    uint32_t good;
    uint32_t missing; // numbers jumped over, without the blocks counted in bad_crc
    uint32_t repeated;
    uint32_t bad_crc;
    uint32_t skipped; // bytes that belong to no good block

    uint32_t next_number;
    uint32_t bad_since_good;
    size_t pending; // bytes waiting in the buffer
    uint8_t buffer[4096 + BLOCK_SIZE];
} checker_t;

void block_make(block_t *block, uint32_t number);

void checker_start(checker_t *checker);

// Where to put the next bytes, and how many fit; then checker_added() with how many came.
uint8_t *checker_space(checker_t *checker, size_t *size);
void checker_added(checker_t *checker, size_t size);

// Counts the piece of a block left at the end.
void checker_finish(checker_t *checker);
