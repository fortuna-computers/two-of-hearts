// The board's I2C bus, shared by the sound codec and, through the level shifter, the monitor.
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef enum {
    BUS_CODEC,
    BUS_MONITOR,
    BUS_DEVICES
} bus_device_t;

typedef enum {
    BUS_OK,
    BUS_NO_ANSWER,
    BUS_TIMEOUT, // the bus itself is in trouble: a line held low, or clocks that don't end
    BUS_WRONG,   // it answers, but with other data than it should
} bus_result_t;

// Frees the bus from a reading that a reset cut short, then looks for shorts and missing pull-ups.
// Only before bus_start().
bool bus_check_lines(void);

bool bus_start(void);

// Checks that the codec and the monitor are there, and prints every address that answers.
bool bus_find_devices(void);

// The speed of the next readings of the monitor.
bool bus_set_monitor_speed(uint32_t hz);

// Reads size bytes from the offset on. The data must be in internal RAM.
bus_result_t bus_read(bus_device_t device, uint8_t offset, uint8_t *data, size_t size);

// BUS_OK only if it is the ES8311.
bus_result_t bus_check_codec(void);

const char *bus_result_name(bus_result_t result);

void bus_print_levels(void);
