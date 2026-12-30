/* /net/ping: a stream for each computer that is pinged. A write sends one, and a read gives the time of an answer. */
#ifndef NET_PING_H
#define NET_PING_H

#include "resolver/resource.h"

/* text: "example.com" or "10.0.0.5". ERROR_FILE_BAD_NAME, ERROR_NETWORK_NONE, ERROR_NO_MEMORY. */
Error ping_open(const char *text, Resource **resource);

/* The driver's event. */
void ping_answered(const void *driver_owner, Error e, uint32_t microseconds);

/* The driver is gone, with all of them. With net_lock. */
void pings_lost(void);

#endif
