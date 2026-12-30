/* The emulator's two network interfaces, a cable and the invented Wi-Fi. Both lead to the PC's
 * connection, and show its addresses. */
#include <arpa/inet.h>
#include <ifaddrs.h>
#include <net/if.h>
#include <net/route.h>
#include <netinet/in.h>
#include <stdio.h>
#include <string.h>

#include "network_internal.h"
#include "pc.h"
#include "platform.h"

static const char *const names[NETWORK_INTERFACES] = { "ethernet", "wifi" };

/* network_lock covers all below. */
static bool connected[NETWORK_INTERFACES] = { [NETWORK_ETHERNET] = true };
/* A fixed one holds what set_interface gave; the others are automatic, and all zeros. */
static NetworkInterface fixed[NETWORK_INTERFACES];
static bool is_fixed[NETWORK_INTERFACES];
static unsigned changes; /* events still to be sent */
char network_name[NETWORK_NAME_SIZE];

/* ---- The cable ---- */

bool network_online(void)
{
    return connected[NETWORK_ETHERNET] || connected[NETWORK_WIFI];
}

unsigned network_take_changes(void)
{
    unsigned n = changes;

    changes = 0;
    return n;
}

void network_forget_settings(void)
{
    memset(is_fixed, 0, sizeof is_fixed);
    network_name[0] = '\0';
    changes = 0;
}

static void changed(void)
{
    if (network_device) {
        changes++;
        network_wake();
    }
}

/* Marks what led outside. Done here, and not by the thread, so that a cable put back at once
 * still breaks them. */
static void cut_connections(void)
{
    for (NetworkConnection *c = network_connections; c; c = c->next)
        if (c->outside) {
            c->cut = true;
            c->failed = true;
        }
}

void network_set_connected(NetworkInterfaceNumber number, bool on)
{
    lock(&network_lock);
    if (connected[number] != on) {
        connected[number] = on;
        if (!network_online())
            cut_connections();
        changed();
    }
    unlock(&network_lock);
}

/* ---- The PC's addresses ---- */

typedef struct {
    NetworkAddress address, gateway, name_server;
    uint8_t prefix;
} Addresses;

/* The interface of the default route with the lowest metric, and its gateway. */
static bool default_route(char name[IF_NAMESIZE], NetworkAddress *gateway)
{
    FILE *f = fopen("/proc/net/route", "r");
    char line[256], interface[IF_NAMESIZE];
    unsigned long best = 0;
    bool found = false;

    if (!f)
        return false;
    while (fgets(line, sizeof line, f)) {
        unsigned destination, via, flags, metric, mask;

        /* Addresses are the bytes as in memory, printed as one number. */
        if (sscanf(line, "%15s %x %x %x %*u %*u %u %x", interface, &destination, &via, &flags,
                   &metric, &mask) != 6 ||
            destination != 0 || mask != 0 || !(flags & RTF_UP) || (found && metric >= best))
            continue;
        found = true;
        best = metric;
        strcpy(name, interface);
        *gateway = (NetworkAddress){ 0 };
        if (flags & RTF_GATEWAY)
            memcpy(gateway->bytes, &via, 4);
    }
    fclose(f);
    return found;
}

static void interface_address(const char *name, Addresses *out)
{
    struct ifaddrs *all;

    if (getifaddrs(&all) != 0)
        return;
    for (struct ifaddrs *i = all; i; i = i->ifa_next) {
        if (strcmp(i->ifa_name, name) != 0 || !i->ifa_addr || i->ifa_addr->sa_family != AF_INET ||
            !i->ifa_netmask)
            continue;
        const struct sockaddr_in *address = (const struct sockaddr_in *)i->ifa_addr;
        const struct sockaddr_in *mask = (const struct sockaddr_in *)i->ifa_netmask;

        memcpy(out->address.bytes, &address->sin_addr, 4);
        out->prefix = (uint8_t)__builtin_popcount(mask->sin_addr.s_addr);
        break;
    }
    freeifaddrs(all);
}

static void first_name_server(NetworkAddress *out)
{
    FILE *f = fopen("/etc/resolv.conf", "r");
    char line[256], text[64];
    struct in_addr address;

    if (!f)
        return;
    while (fgets(line, sizeof line, f))
        if (sscanf(line, "nameserver %63s", text) == 1 &&
            inet_pton(AF_INET, text, &address) == 1) {
            memcpy(out->bytes, &address, 4);
            break;
        }
    fclose(f);
}

/* What the PC doesn't have stays zeros. */
static Addresses pc_addresses(void)
{
    Addresses a = { 0 };
    char name[IF_NAMESIZE];

    if (default_route(name, &a.gateway))
        interface_address(name, &a);
    first_name_server(&a.name_server);
    return a;
}

/* ---- The calls ---- */

Error network_interfaces_list(Device *d, NetworkInterface *list, unsigned size, unsigned *count)
{
    Addresses pc = pc_addresses(); /* before the lock: it reads files */

    (void)d;
    lock(&network_lock);
    for (unsigned i = 0; i < NETWORK_INTERFACES && i < size; i++) {
        NetworkInterface *out = &list[i];

        if (is_fixed[i]) {
            *out = fixed[i];
        } else {
            *out = (NetworkInterface){ .automatic = true };
            if (connected[i]) {
                out->address = pc.address;
                out->gateway = pc.gateway;
                out->name_server = pc.name_server;
                out->prefix = pc.prefix;
            }
        }
        strcpy(out->name, names[i]);
        out->connected = connected[i];
    }
    *count = NETWORK_INTERFACES;
    unlock(&network_lock);
    return OK;
}

/* Only the IPv4 address itself is kept. */
static NetworkAddress kept(const NetworkAddress *a)
{
    NetworkAddress out = { 0 };

    memcpy(out.bytes, a->bytes, 4);
    return out;
}

static bool same_addresses(const NetworkInterface *a, const NetworkInterface *b)
{
    return memcmp(a->address.bytes, b->address.bytes, 4) == 0 &&
           memcmp(a->gateway.bytes, b->gateway.bytes, 4) == 0 &&
           memcmp(a->name_server.bytes, b->name_server.bytes, 4) == 0 && a->prefix == b->prefix;
}

Error network_interfaces_set(Device *d, const NetworkInterface *interface)
{
    unsigned i = 0;

    (void)d;
    while (i < NETWORK_INTERFACES &&
           strncmp(interface->name, names[i], sizeof interface->name) != 0)
        i++;
    if (i == NETWORK_INTERFACES)
        return ERROR_BAD_REQUEST;

    NetworkInterface wanted = { 0 };
    if (!interface->automatic) {
        if (interface->address.v6 || interface->gateway.v6 || interface->name_server.v6 ||
            interface->prefix > 32)
            return ERROR_BAD_REQUEST;
        wanted.address = kept(&interface->address);
        wanted.gateway = kept(&interface->gateway);
        wanted.name_server = kept(&interface->name_server);
        wanted.prefix = interface->prefix;
    }

    lock(&network_lock);
    if (is_fixed[i] == interface->automatic ||
        (is_fixed[i] && !same_addresses(&fixed[i], &wanted))) {
        is_fixed[i] = !interface->automatic;
        fixed[i] = wanted;
        changed();
    }
    unlock(&network_lock);
    return OK;
}

Error network_interfaces_set_name(Device *d, const char *name)
{
    (void)d;
    lock(&network_lock);
    snprintf(network_name, sizeof network_name, "%s", name);
    unlock(&network_lock);
    return OK;
}
