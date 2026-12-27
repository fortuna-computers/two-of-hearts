// Stopping Ethernet at the PC's request, beside the speed test (../../wifi/main/server.h). One
// command per connection to TCP port 5002, answered with "OK"; the rest is told by the log, since the
// connection ends with Ethernet:
//   RESTART  stops Ethernet and starts it again
//   STOP     the same, but first waits for somebody to press BOOT, whose pin must be free again.
//            Prints "PRESS BOOT" when it is time, and "BOOT works" after it.
#pragma once

// Returns only on a failure.
void control_run(void);
