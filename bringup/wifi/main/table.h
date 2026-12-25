// The noise that both sides send: byte n of a stream is byte n % TABLE_SIZE of the table.
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

// A prime, so that the table lines up with no buffer.
#define TABLE_SIZE 262139
// The most that table_at() gives, and table_wrong() takes, at once.
#define TABLE_PIECE 16384

bool table_make(void);
uint32_t table_crc(void);

// TABLE_PIECE bytes of the stream, from this position on.
const uint8_t *table_at(uint64_t position);

// How many bytes differ from the stream.
size_t table_wrong(uint64_t position, const uint8_t *data, size_t size);
