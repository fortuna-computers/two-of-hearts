// The Nano's microSD card, on 4 lines, and its power switch.
// LDO 4, which feeds it, must already be on at 3.3 V.
#pragma once

#include <stdbool.h>

#define CARD_PATH "/sd"

// Starts the card at up to `max_khz` and mounts its FAT32 at CARD_PATH; says what failed.
// It never formats.
bool card_mount(int max_khz);

void card_unmount(void);

// Prints the mounted card's data, clock and number of lines.
void card_print(void);

// The mounted card's real clock: a card may not reach the one asked for.
int card_khz(void);

// Off for half a second. Only with the card unmounted.
void card_power_cycle(void);
