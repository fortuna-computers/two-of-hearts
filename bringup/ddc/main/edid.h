// What a monitor says about itself: the first block of its EDID. Nothing here uses the I2C bus.
#pragma once

#include <stdbool.h>
#include <stdint.h>

#define EDID_BLOCK_SIZE 128
#define EDID_HEADER_SIZE 8

extern const uint8_t edid_header[EDID_HEADER_SIZE];

bool edid_header_ok(const uint8_t *block);
bool edid_sum_ok(const uint8_t block[EDID_BLOCK_SIZE]);

// How many blocks come after the first.
int edid_extra_blocks(const uint8_t block[EDID_BLOCK_SIZE]);

void edid_print_raw(const uint8_t block[EDID_BLOCK_SIZE]);

// Leaves out the serial number.
void edid_print(const uint8_t block[EDID_BLOCK_SIZE]);
