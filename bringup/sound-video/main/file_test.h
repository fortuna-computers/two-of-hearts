// Writes and reads one 16 MB file on the mounted card, in blocks of 64 KB, and checks it.
// Every function says what failed. Speeds are in MB/s, of 1,000,000 bytes.
#pragma once

#include <stdbool.h>
#include <stdint.h>

#define FILE_BLOCK_SIZE (64 * 1024)
#define FILE_SIZE (16 * 1024 * 1024)

// False if the card has less than 32 MB free, or a file with our name that isn't ours.
// Only then may the functions below be used: they replace or delete the file.
bool file_check_room(void);

// FILE_BLOCK_SIZE bytes, aligned so that the card's DMA uses them with no copy.
// `caps` chooses the memory. NULL if there is none.
void *file_alloc_block(uint32_t caps);

// The seed marks the contents: use another one at each write, to tell old data from new.
bool file_write(void *block, uint32_t seed, double *speed);
bool file_read(void *block, double *speed);

// Reads the file again and reports the first wrong byte.
bool file_compare(void *block, uint32_t seed);

// True also if there is no file.
bool file_delete(void);
