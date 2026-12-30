/* /net/interfaces: the addresses of the computer, one database for each interface, and Ethernet's fixed address.
 * Full description: doc/internals/net.md */
#ifndef NET_INTERFACES_H
#define NET_INTERFACES_H

#include "net/address.h"
#include "part.h"
#include "resolver/resource.h"

/* What was last seen of one. Made when the driver first has it, and never freed. net_lock covers it. */
typedef struct Interface Interface;
struct Interface {
    Resource resource; /* first */
    Interface *next;
    char name[sizeof((NetworkInterface *)0)->name];
    bool present; /* the driver has it. If not, all below is empty */
    bool connected, automatic;
    char address[ADDRESS_SIZE], gateway[ADDRESS_SIZE], name_server[ADDRESS_SIZE]; /* "": none */
    unsigned prefix;
};

extern Interface *interfaces; /* covered by net_lock */
extern const Value interface_values[]; /* of each, for the part */

void interfaces_init(void);

/* Asks the driver, and tells who subscribed of what is new. Without a driver there are none. */
Error interfaces_refresh(void);

/* The names of all. */
Error interfaces_list(Names *names);

/* inside: what comes after /net/interfaces/. */
Error interface_open(const char *inside, Resource **resource);

/* Reads Ethernet's fixed address. When the settings are ready. */
void interfaces_read_settings(void);

/* Gives it to the driver. In the thread `net`. */
void interfaces_give(void);

#endif
