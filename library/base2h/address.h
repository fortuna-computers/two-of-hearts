/* base2h: addresses of the network as the kernel writes them, "10.0.0.5:80" and "[::1]:80", and back. */
#ifndef BASE2H_ADDRESS_H
#define BASE2H_ADDRESS_H

#include "network.h"

#define ADDRESS_TEXT_SIZE 264 /* of the longest: a name of 253 characters and its port, or a little more */

/* The digits, and a final zero, which is where it returns. */
char *write_number(char *to, unsigned number);

/* False: NULL, empty, too long, or with a "/", which would lead to another path. The kernel checks the rest. */
bool address_to_text(const char *address, uint16_t port, char text[ADDRESS_TEXT_SIZE]);

/* Of what the kernel wrote. Anything else gives "" and 0. */
void address_from_text(const char *text, B2hAddress *address);

/* In numbers, not a name. Of IPv6 only that it can't be anything else. */
bool address_is_number(const char *address);

#endif
