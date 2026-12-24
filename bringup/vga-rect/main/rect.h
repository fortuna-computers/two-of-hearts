// Rectangles of 8-bit pixels, copied by the 2D-DMA or the CPU and filled by the PPA. Each
// operation returns when it is finished; false if it failed, with the reason printed.
#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "picture.h"

// The interrupts go to the core that calls it.
bool rect_init(void);

// `to` says where in `to_picture`, and how big; the source has its top left at (from_x, from_y).
typedef bool (*rect_copy_t)(const picture_t *from_picture, int from_x, int from_y,
                            const picture_t *to_picture, rect_t to);

bool rect_copy_dma(const picture_t *from_picture, int from_x, int from_y,
                   const picture_t *to_picture, rect_t to);

// The same with bursts of 128 bytes, instead of the driver's 32.
bool rect_copy_dma_burst128(const picture_t *from_picture, int from_x, int from_y,
                            const picture_t *to_picture, rect_t to);

bool rect_copy_cpu(const picture_t *from_picture, int from_x, int from_y,
                   const picture_t *to_picture, rect_t to);

// The two halves of rect_copy_dma(), to time the first, which is the CPU's part.
bool rect_start_dma(const picture_t *from_picture, int from_x, int from_y,
                    const picture_t *to_picture, rect_t to);
bool rect_wait_dma(void);

// `picture` must come from picture_alloc(), with a size in bytes that is a multiple of 64.
bool rect_fill(const picture_t *picture, rect_t to, uint8_t value);
