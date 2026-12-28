// The microSD slot, with or without a card in it: the ways to ask whether there is one.
// No file system, and nothing is ever written to the card.
// LDO 4, which feeds the card, must already be on at 3.3 V.
#pragma once

#include <stdbool.h>

#include "esp_err.h"

// Once, before the others.
bool slot_init(void);

// Everything a new card needs before its sectors can be read, at 40 MHz and on 4 lines.
// Also right for a card that was already started.
esp_err_t slot_start_card(void);

// Asks a started card for its status (CMD13). ESP_OK if it is still there.
esp_err_t slot_ask_status(void);

// Two commands (CMD0 and CMD8) that a card not started yet answers. ESP_OK if there is one.
// The first resets the card, so a started one must be started again.
// Cards of up to 2 GB from before 2006 don't know CMD8, and look like an empty slot.
esp_err_t slot_probe(void);

// Reads the first sectors of a started card.
esp_err_t slot_read(void);

void slot_print_card(void);
