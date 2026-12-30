/* TCP connections: each one with its states, and its folder in /net/tcp/connections, with `data` and `settings`. */
#ifndef NET_CONNECTION_H
#define NET_CONNECTION_H

#include "devices/network.h"
#include "part.h"
#include "resolver/resource.h"

/* Makes a connection to what the text says, with the lowest free number for a name, and begins to connect:
 * *data is its stream, whose `opened` tells the rest. ERROR_FILE_BAD_NAME, ERROR_NETWORK_NONE; ERROR_NO_MEMORY:
 * also if there are too many. */
Error connection_open_new(const char *to, Resource **data);

/* What is at "7", "7/data" or "7/settings". ERROR_FILE_NOT_FOUND; ERROR_IN_USE: `data` opens only once. */
Error connection_open_inside(const char *path, Resource **resource);

/* The names of all. */
Error connections_list(Names *names);

/* The thread `net`: goes on with those that an event was about. */
void connections_run(void);

/* The driver's events, with the owner that the driver was given. */
void connection_connected(const void *owner);
void connection_has_data(const void *owner);
void connection_has_room(const void *owner);
void connection_failed(const void *owner, Error e);

/* The driver is gone, with all of them. With net_lock. */
void connections_lost(void);

/* Of the part `net`, with the searches too. Covered by net_lock. */
extern const Value net_values[];

#endif
