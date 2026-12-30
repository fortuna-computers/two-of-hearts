/* TCP servers: a port, whose visitors become connections, and the stream that tells of each. */
#ifndef NET_SERVER_H
#define NET_SERVER_H

#include "net/entry.h"

/* A server, for begin.h. name: NULL for a number. NULL without memory. */
Entry *server_new(const char *name);

/* The driver's event. */
void server_has_visitor(const void *owner);

#endif
