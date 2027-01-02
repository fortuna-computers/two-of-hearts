/* posix.1: names, services and interfaces of the network, for its own code. */
#ifndef POSIX_NETWORK_H
#define POSIX_NETWORK_H

#include <netinet/in.h>
#include <stdbool.h>

/* ---- Services: network-tables.c ---- */

typedef struct {
    char name[13];
    unsigned short port;
    bool tcp, udp;
} Service;

/* protocol: IPPROTO_TCP, IPPROTO_UDP, or 0: any. NULL: not known. */
const Service *find_service(const char *name, int protocol);
const Service *find_service_at(unsigned port, int protocol);

/* ---- Interfaces: interfaces.c ---- */

/* This computer's address on the way to that one. 0.0.0.0: not known. */
struct in_addr interface_address_toward(struct in_addr there);

#endif
