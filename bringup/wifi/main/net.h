// The Wi-Fi of the Nano, through the ESP32-C6. Each function prints what it does and, on a failure,
// a FAILED line; none prints the network's name or password.
#pragma once

#include <stdbool.h>

// Starts the C6 and the radio.
bool net_start(void);

// Lists the access points of our network. False if there is none.
bool net_scan(void);

// Connects to the strongest one and waits for an address.
bool net_connect(void);

// A connection that falls without this call prints a LOST line and is tried again once.
bool net_disconnect(void);
