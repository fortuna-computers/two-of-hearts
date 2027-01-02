/* posix.1: the computer's ways to a network, from /net/interfaces. There is none for 127.0.0.1. */
#include "network.h"
#include "posix.h"

#include <arpa/inet.h>
#include <ifaddrs.h>
#include <net/if.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* All that the kernel may have. The number of each is its place, from 1, so it never changes. */
static const char names[][IF_NAMESIZE] = { "ethernet", "wifi" };

enum { NAMES = sizeof names / sizeof names[0] };

typedef struct {
    bool connected, has_gateway;
    struct in_addr address, mask; /* zeros: none */
} Interface;

/* false: there is none, without a driver of the network. */
static bool read_interface(int i, Interface *interface)
{
    char path[sizeof "/net/interfaces/" + IF_NAMESIZE], text[INET6_ADDRSTRLEN];
    Database *db;
    int64_t prefix = 0;

    *interface = (Interface){ 0 };
    stpcpy(stpcpy(path, "/net/interfaces/"), names[i]);
    if (res2h_db_open(path, OPEN_READ, &db, NULL, 0) != OK)
        return false;
    res2h_db_get_bool(db, "connected", &interface->connected);
    if (res2h_db_get_text(db, "gateway", text, sizeof text, NULL) == OK)
        interface->has_gateway = text[0] != '\0';
    if (res2h_db_get_text(db, "address", text, sizeof text, NULL) == OK &&
        inet_pton(AF_INET, text, &interface->address) == 1 && res2h_db_get_int(db, "prefix", &prefix) == OK &&
        prefix > 0 && prefix <= 32)
        interface->mask.s_addr = htonl(UINT32_MAX << (32 - prefix));
    res2h_db_close(db);
    return true;
}

struct in_addr interface_address_toward(struct in_addr there)
{
    struct in_addr best = { 0 };

    if (ntohl(there.s_addr) >> 24 == IN_LOOPBACKNET)
        return (struct in_addr){ htonl(INADDR_LOOPBACK) };
    for (int i = 0; i < NAMES; i++) {
        Interface one;

        if (!read_interface(i, &one) || !one.connected || one.address.s_addr == 0)
            continue;
        if (((one.address.s_addr ^ there.s_addr) & one.mask.s_addr) == 0) /* in its own network */
            return one.address;
        if (best.s_addr == 0 && one.has_gateway)
            best = one.address;
    }
    return best;
}

/* ---- net/if.h ---- */

PUBLIC unsigned if_nametoindex(const char *name)
{
    Interface unused;

    for (int i = 0; i < NAMES; i++)
        if (strcmp(names[i], name) == 0 && read_interface(i, &unused))
            return (unsigned)i + 1;
    errno = ENODEV;
    return 0;
}

PUBLIC char *if_indextoname(unsigned number, char *name)
{
    Interface unused;

    if (number >= 1 && number <= NAMES && read_interface((int)number - 1, &unused))
        return strcpy(name, names[number - 1]);
    errno = ENXIO;
    return NULL;
}

/* One piece of memory, as musl's if_freenameindex wants it. */
PUBLIC struct if_nameindex *if_nameindex(void)
{
    struct if_nameindex *all = calloc(NAMES + 1, sizeof *all);
    int count = 0;
    Interface unused;

    if (!all) {
        errno = ENOBUFS;
        return NULL;
    }
    for (int i = 0; i < NAMES; i++)
        if (read_interface(i, &unused))
            all[count++] = (struct if_nameindex){ .if_index = (unsigned)i + 1, .if_name = (char *)names[i] };
    return all;
}

/* ---- ifaddrs.h ---- */

typedef struct {
    struct ifaddrs told; /* first */
    struct sockaddr_in address, mask, everybody;
} Told;

static struct sockaddr_in as_socket_address(uint32_t address)
{
    return (struct sockaddr_in){ .sin_family = AF_INET, .sin_addr.s_addr = address };
}

PUBLIC void freeifaddrs(struct ifaddrs *all)
{
    while (all) {
        struct ifaddrs *next = all->ifa_next;

        free(all);
        all = next;
    }
}

static Told *tell_interface(int i, const Interface *interface)
{
    Told *told = calloc(1, sizeof *told);

    if (!told)
        return NULL;
    told->told.ifa_name = (char *)names[i];
    told->told.ifa_flags = IFF_BROADCAST | (interface->connected ? IFF_UP | IFF_RUNNING : 0);
    if (interface->address.s_addr != 0) {
        const uint32_t address = interface->address.s_addr, mask = interface->mask.s_addr;

        told->address = as_socket_address(address);
        told->mask = as_socket_address(mask);
        told->everybody = as_socket_address(address | ~mask);
        told->told.ifa_addr = (struct sockaddr *)&told->address;
        told->told.ifa_netmask = (struct sockaddr *)&told->mask;
        told->told.ifa_broadaddr = (struct sockaddr *)&told->everybody;
    }
    return told;
}

PUBLIC int getifaddrs(struct ifaddrs **all)
{
    struct ifaddrs *first = NULL, **link = &first;

    for (int i = 0; i < NAMES; i++) {
        Interface interface;

        if (!read_interface(i, &interface))
            continue;

        Told *told = tell_interface(i, &interface);

        if (!told) {
            freeifaddrs(first);
            return -1;
        }
        *link = &told->told;
        link = &told->told.ifa_next;
    }
    *all = first;
    return 0;
}
