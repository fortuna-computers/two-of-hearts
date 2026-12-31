/* Addresses as text and back: "10.0.0.5:80", "[::1]:80", "example.com:80"; without a port "::1" has no
 * brackets. No state.
 * Full description: doc/internals/net.md */
#ifndef NET_ADDRESS_H
#define NET_ADDRESS_H

#include "devices/network.h"

#define HOST_SIZE 254   /* of a name, with the final zero */
#define ADDRESS_SIZE 48 /* of the longest text, "[...]:65535", with the final zero */

/* What a program asked to reach. */
typedef struct {
    char host[HOST_SIZE];   /* a name to look up, or "": the address has it all */
    NetworkAddress address; /* with a host, only its port */
} Destination;

/* False if it isn't right: also without a port. "localhost" is 127.0.0.1. */
bool destination_from_text(const char *text, Destination *to);

/* One of this computer's: only numbers or "localhost", and the port can be 0. All zeros is any address. */
bool own_address_from_text(const char *text, NetworkAddress *own);

/* All of the text, from 1 to 65535. */
bool port_from_text(const char *text, uint16_t *port);

/* The same as destination_from_text for a text without port: "example.com", "10.0.0.5", "::1". */
bool host_from_text(const char *text, Destination *to);

/* Only letters, digits, "-", "." and "_", and not too long. */
bool host_is_name(const char *host);

/* In capitals too. */
bool host_is_localhost(const char *host);

/* With the port, unless it is 0. */
void address_to_text(const NetworkAddress *address, char text[ADDRESS_SIZE]);

/* 127.x.x.x or ::1, which need no network. */
bool address_is_this_computer(const NetworkAddress *address);

#endif
