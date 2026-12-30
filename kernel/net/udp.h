/* UDP: clients, which send to one address and hear only it; servers, which hear anyone; and the streams that
 * answer who wrote to a server. What clients and servers share with TCP is in entry.h. */
#ifndef NET_UDP_H
#define NET_UDP_H

#include "net/entry.h"

/* For begin.h. name: NULL for a number. NULL without memory. */
Entry *udp_new_client(const char *name, const char *to);
Entry *udp_new_server(const char *name);

/* path: "5000/10.0.0.5:53124". Sends to that address from the port of a server. ERROR_FILE_NOT_FOUND: nobody serves
 * the port, or it isn't an address; ERROR_NO_MEMORY. */
Error udp_open_answer(const char *path, Resource **resource);

#endif
