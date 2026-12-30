/* TCP servers: a port, whose visitors become connections, and the stream that tells of each. */
#ifndef NET_SERVER_H
#define NET_SERVER_H

#include "net/entry.h"

/* Serves this port, with the lowest free number for a name; *data is its stream. ERROR_NETWORK_NONE: there is no
 * driver; ERROR_NETWORK_PORT_IN_USE, ERROR_NO_MEMORY. */
Error server_open_new(uint16_t port, Resource **data);

/* The same with a name, for who opens `data` later. port 0: any free one. ERROR_FILE_EXISTS too. */
Error server_create(const char *name, uint16_t port);

/* The driver's event. */
void server_has_visitor(const void *owner);

#endif
