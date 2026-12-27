// The Wi-Fi of the Nano, through the ESP32-C6: bringup/wifi's code, less what link_start() has
// already done here. Each function prints what it does and, on a failure, a FAILED line; none
// prints the network's name or password.
#pragma once

#include <stdbool.h>

// Starts the radio. After link_start(), which starts the C6, NVS and the event loop.
bool net_start(void);

// Connects to our network's strongest access point and waits for an address. A connection that
// falls later prints a LOST line and is tried again once.
bool net_connect(void);
