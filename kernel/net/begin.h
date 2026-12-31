/* How a connection or server begins, of TCP or UDP: by its short path, or created with a name. */
#ifndef NET_BEGIN_H
#define NET_BEGIN_H

#include "net/entry.h"

/* Makes a connection to what the text says, with the lowest free number for a name, and begins to connect:
 * *data is its stream, whose `opened` tells the rest. ERROR_FILE_BAD_NAME, ERROR_NETWORK_NONE; ERROR_NO_MEMORY:
 * also if there are too many. */
Error begin_connection(Protocol protocol, const char *to, Resource **data);

/* The same with a name, for who opens `data` later, which doesn't wait. What is wrong with the network or with
 * `from` is told there. from NULL: any address and port of this computer. ERROR_BAD_REQUEST: the text of `to`;
 * ERROR_FILE_EXISTS, ERROR_NO_MEMORY. */
Error begin_created_connection(Protocol protocol, const char *name, const char *to, const NetworkAddress *from);

/* Serves this address, or any with zeros. name NULL: the lowest free number. Port 0: any free one. data NULL:
 * somebody opens it later. ERROR_NETWORK_NONE: there is no driver; ERROR_BAD_REQUEST: the address isn't this
 * computer's; ERROR_NETWORK_PORT_IN_USE, also if the other server has another address; ERROR_FILE_EXISTS,
 * ERROR_NO_MEMORY. */
Error begin_server(Protocol protocol, const char *name, const NetworkAddress *at, Resource **data);

/* The driver's side of a server or of UDP, whose owner and `own` are already set. *here: its address, with the
 * real port. With `calling`. */
Error begin_port(Entry *e, NetworkAddress *here);

#endif
