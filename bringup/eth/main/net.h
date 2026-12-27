// The Nano's Ethernet, with a fixed address. Each function prints what it does and, on a failure, a
// FAILED line. Every change of the link prints "LINK up, ..." or "LINK down".
#pragma once

#include <stdbool.h>

#define NET_ADDRESS "10.42.0.2"

// Starts the hardware and prints what it found. While it runs, nobody may press BOOT: its pin,
// GPIO 35, is one that the P4 drives. Call it from core 0, where all of the network stays.
bool net_start(void);

// Waits for a link, which must be 100 Mbit/s full duplex.
bool net_wait_link(void);

// Stops the hardware and gives everything back, also GPIO 35.
bool net_stop(void);
