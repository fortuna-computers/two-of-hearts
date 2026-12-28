// How the C6 shares its radio between Wi-Fi and Bluetooth, for trials. Only with the C6's firmware
// built with MODE=trial, which includes this file too: the messages between the two chips.
#pragma once

#include <stdbool.h>
#include <stdint.h>

#define SHARE_REQUEST 1             // one byte: a share_mode_t
#define SHARE_ANSWER 2              // a share_answer_t, about 1.5 s later
#define SHARE_MAX_SLICES 8

typedef enum {
    SHARE_USUAL,
    SHARE_PREFER_WIFI,
    SHARE_BLUETOOTH_STANDBY,        // a status meant for Bluetooth mesh
    SHARE_NO_SLICES,                // only priorities decide
} share_mode_t;

typedef struct {
    int32_t error;                  // an esp_err_t
    uint32_t interval;              // as the library gives them, in units it doesn't document
    uint8_t mode, period;
    uint16_t slices[SHARE_MAX_SLICES];  // milliseconds spent in each, of one second
} share_answer_t;

// Prints the C6's answer. False if it refused or didn't answer: then it has the usual firmware.
bool share_set(int mode);
