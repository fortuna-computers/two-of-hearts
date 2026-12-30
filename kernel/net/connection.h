/* TCP connections: those that a program starts, and the visitors of a server. What they share with servers and UDP
 * is in entry.h. */
#ifndef NET_CONNECTION_H
#define NET_CONNECTION_H

#include "net/entry.h"

/* A connection to what the text says, for begin.h. NULL for a number, and without `to` for a visitor. NULL without
 * memory. */
Entry *connection_new(const char *name, const char *to);

/* A visitor of this server, open, but not in the list and without anything of the driver. NULL without
 * memory. */
Entry *connection_new_visitor(Entry *server);

/* Has the server's stream not given it yet? With net_lock. */
bool connection_is_unread(const Entry *visitor);
void connection_set_read(Entry *visitor);

/* The driver's events, with the owner that the driver was given. */
void connection_connected(const void *owner);
void connection_failed(const void *owner, Error e);

#endif
