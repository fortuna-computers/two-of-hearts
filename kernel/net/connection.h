/* TCP connections: those that a program starts, by a path or created, and the visitors of a server.
 * What they share with servers is in entry.h. */
#ifndef NET_CONNECTION_H
#define NET_CONNECTION_H

#include "net/entry.h"

/* Makes a connection to what the text says, with the lowest free number for a name, and begins to connect:
 * *data is its stream, whose `opened` tells the rest. ERROR_FILE_BAD_NAME, ERROR_NETWORK_NONE; ERROR_NO_MEMORY:
 * also if there are too many. */
Error connection_open_new(const char *to, Resource **data);

/* The same with a name, for who opens `data` later, which doesn't wait. What is wrong with the network is told
 * there. ERROR_BAD_REQUEST: the address; ERROR_FILE_EXISTS, ERROR_NO_MEMORY. */
Error connection_create(const char *name, const char *to);

/* A visitor of this server, open, but not in the list and without anything of the driver. NULL without
 * memory. */
Entry *connection_new_visitor(Entry *server);

/* Has the server's stream not given it yet? With net_lock. */
bool connection_is_unread(const Entry *visitor);
void connection_set_read(Entry *visitor);

/* The driver's events, with the owner that the driver was given. */
void connection_connected(const void *owner);
void connection_has_data(const void *owner);
void connection_has_room(const void *owner);
void connection_failed(const void *owner, Error e);

#endif
