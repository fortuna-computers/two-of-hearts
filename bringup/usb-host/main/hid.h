// The keyboards and mice on the USB port. A device has one or more interfaces, each with its own
// reports. For the main task only.
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "usb/hid_host.h"

#define HID_MAX_REPORT 64           // the longest at full speed

typedef enum {
    HID_KEYBOARD,                   // in the boot protocol: always the same 8 bytes
    HID_MOUSE,                      // in its own protocol
    HID_OTHER,
} hid_kind_t;

typedef struct {
    hid_host_device_handle_t handle;
    uint8_t address;
    uint8_t number;
    hid_kind_t kind;
    uint32_t product;               // VID and PID: tells one device from another
    bool used;
    volatile bool gone;             // set as soon as the library knows
} hid_interface_t;

typedef enum {
    HID_FOUND,
    HID_REPORT,
    HID_ERROR,                      // a transfer failed; the interface sends no more reports
    HID_GONE,                       // the interface is valid only until the next hid_wait()
} hid_event_type_t;

typedef struct {
    hid_event_type_t type;
    hid_interface_t *interface;
    size_t length;
    uint8_t report[HID_MAX_REPORT];
} hid_event_t;

// After usb_port_start().
bool hid_start(void);

// Waits for an event, opening the interfaces that arrive and closing those that leave.
// False if none came in time.
bool hid_wait(hid_event_t *event, int timeout_ms);

// The description of the interface's reports, or NULL.
const uint8_t *hid_map(const hid_interface_t *interface, size_t *length);

bool hid_set_caps_light(const hid_interface_t *interface, bool on);

int hid_lost_reports(void);         // because this program was too slow to read them
