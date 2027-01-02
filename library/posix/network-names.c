/* posix.1: names of the network, from /net/names. The older functions that aren't here are musl's, on these. */
#include "network.h"
#include "threads.h"

#include <arpa/inet.h>
#include <netdb.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../base2h/network.h"

#define ADDRESSES_MOST 16 /* of one name */

#define KNOWN_HINTS (AI_PASSIVE | AI_CANONNAME | AI_NUMERICHOST | AI_V4MAPPED | AI_ALL | AI_ADDRCONFIG | AI_NUMERICSERV)
#define KNOWN_FLAGS (NI_NUMERICHOST | NI_NUMERICSERV | NI_NOFQDN | NI_NAMEREQD | NI_DGRAM | NI_NUMERICSCOPE)

PUBLIC int *__h_errno_location(void)
{
    return &own_thread()->host_error;
}

/* ---- Asking the kernel ---- */

/* As an EAI_. */
static int error_of_name(Error e)
{
    switch (e) {
    case OK: return 0;
    case ERROR_NO_MEMORY: return EAI_MEMORY;
    case ERROR_BAD_REQUEST: /* it can't be a name */
    case ERROR_NETWORK_NOT_FOUND: return EAI_NONAME;
    case ERROR_TIME_LIMIT:
    case ERROR_GONE: /* the driver has stopped */
    case ERROR_NETWORK_NONE:
    case ERROR_NETWORK_UNREACHABLE:
    case ERROR_NETWORK_CONNECTION_LOST: return EAI_AGAIN;
    default: return EAI_FAIL;
    }
}

/* The IPv4 addresses of a name, or of an address in numbers. Waits for at most 30 s, as the kernel does. 0, or an EAI_. */
static int find_addresses(const char *name, bool only_numbers, struct in_addr list[ADDRESSES_MOST], int *count)
{
    B2hAddress found[ADDRESSES_MOST];
    int all = 0;
    Error e;

    *count = 0;
    if (inet_aton(name, &list[0])) {
        *count = 1;
        return 0;
    }
    if (only_numbers)
        return EAI_NONAME;
    do /* the function of a signal doesn't end it, as in Linux */
        e = b2h_network_addresses(name, found, ADDRESSES_MOST, &all, FOREVER);
    while (e == ERROR_INTERRUPTED);
    for (int i = 0; e == OK && i < all; i++)
        if (inet_pton(AF_INET, found[i].address, &list[*count]) == 1)
            (*count)++;
    return e != OK ? error_of_name(e) : *count > 0 ? 0 : EAI_NONAME;
}

/* The name of an address. An error also where the driver can't ask, as on the Nano. */
static Error find_name(struct in_addr address, char name[NI_MAXHOST])
{
    char path[sizeof "/net/names/" + INET_ADDRSTRLEN];
    Database *db;
    Error e;

    inet_ntop(AF_INET, &address, stpcpy(path, "/net/names/"), INET_ADDRSTRLEN);
    do
        e = res2h_db_open(path, OPEN_READ, &db, NULL, FOREVER);
    while (e == ERROR_INTERRUPTED);
    if (e != OK)
        return e;
    e = res2h_db_get_text(db, "name", name, NI_MAXHOST, NULL);
    res2h_db_close(db);
    return e;
}

/* ---- getaddrinfo ---- */

/* Each result is a piece of memory of its own, so that a part of the list can be freed too. */
typedef struct {
    struct addrinfo info; /* first */
    struct sockaddr_in address;
    char name[]; /* of AI_CANONNAME */
} Result;

/* The two ways to use a port. */
static const struct {
    int type, protocol;
} ways[] = { { SOCK_STREAM, IPPROTO_TCP }, { SOCK_DGRAM, IPPROTO_UDP } };

enum { WAYS = sizeof ways / sizeof ways[0] };

static bool is_asked(int way, const struct addrinfo *hints)
{
    return (hints->ai_socktype == 0 || hints->ai_socktype == ways[way].type) &&
           (hints->ai_protocol == 0 || hints->ai_protocol == ways[way].protocol);
}

/* The port for each way, or -1: not for this one. 0, or an EAI_. */
static int find_ports(const char *service, const struct addrinfo *hints, int ports[WAYS])
{
    char *end = NULL;
    const unsigned long number = service ? strtoul(service, &end, 10) : 0;
    const bool is_number = !service || (*service >= '0' && *service <= '9' && !*end);
    bool any_way = false, any_port = false;

    for (int i = 0; i < WAYS; i++) {
        const bool asked = is_asked(i, hints);
        const Service *known = is_number || !asked ? NULL : find_service(service, ways[i].protocol);

        ports[i] = !asked ? -1 : is_number ? (int)(number > UINT16_MAX ? -1 : (long)number) : known ? known->port : -1;
        any_way |= asked;
        any_port |= ports[i] >= 0;
    }
    return !any_way                                                  ? EAI_SOCKTYPE
           : !is_number && hints->ai_flags & AI_NUMERICSERV ? EAI_NONAME
           : !any_port                                               ? EAI_SERVICE
                                                                     : 0;
}

static struct addrinfo *make_result(int way, struct in_addr address, int port, const char *name, int flags)
{
    Result *result = calloc(1, sizeof *result + (name ? strlen(name) + 1 : 0));

    if (!result)
        return NULL;
    result->address = (struct sockaddr_in){ .sin_family = AF_INET, .sin_port = htons((uint16_t)port), .sin_addr = address };
    result->info = (struct addrinfo){ .ai_flags = flags, .ai_family = AF_INET, .ai_socktype = ways[way].type,
                                      .ai_protocol = ways[way].protocol, .ai_addrlen = sizeof result->address,
                                      .ai_addr = (struct sockaddr *)&result->address };
    if (name)
        result->info.ai_canonname = strcpy(result->name, name);
    return &result->info;
}

PUBLIC void freeaddrinfo(struct addrinfo *list)
{
    while (list) {
        struct addrinfo *next = list->ai_next;

        free(list);
        list = next;
    }
}

static int check_hints(const char *name, const char *service, const struct addrinfo *hints)
{
    if (!name && !service)
        return EAI_NONAME;
    if (hints->ai_flags & ~KNOWN_HINTS || (hints->ai_flags & AI_CANONNAME && !name))
        return EAI_BADFLAGS;
    return hints->ai_family == AF_UNSPEC || hints->ai_family == AF_INET ? 0 : EAI_FAMILY;
}

PUBLIC int getaddrinfo(const char *restrict name, const char *restrict service, const struct addrinfo *restrict given,
                       struct addrinfo **restrict list)
{
    static const struct addrinfo none = { 0 };
    const struct addrinfo *hints = given ? given : &none;
    struct in_addr addresses[ADDRESSES_MOST];
    struct addrinfo *first = NULL, **link = &first;
    int ports[WAYS], count = 1, error = check_hints(name, service, hints);

    if (!error)
        error = find_ports(service, hints, ports);
    if (!error && name)
        error = find_addresses(name, hints->ai_flags & AI_NUMERICHOST, addresses, &count);
    if (error)
        return error;
    if (!name)
        addresses[0].s_addr = htonl(hints->ai_flags & AI_PASSIVE ? INADDR_ANY : INADDR_LOOPBACK);
    for (int i = 0; i < count; i++)
        for (int way = 0; way < WAYS; way++) {
            if (ports[way] < 0)
                continue;
            *link = make_result(way, addresses[i], ports[way], !first && hints->ai_flags & AI_CANONNAME ? name : NULL,
                                hints->ai_flags);
            if (!*link) {
                freeaddrinfo(first);
                return EAI_MEMORY;
            }
            link = &(*link)->ai_next;
        }
    *list = first;
    return 0;
}

/* ---- getnameinfo ---- */

/* 0, or EAI_OVERFLOW. */
static int give_text(const char *text, char *to, socklen_t size)
{
    if (strlen(text) >= size)
        return EAI_OVERFLOW;
    strcpy(to, text);
    return 0;
}

static int give_host(struct in_addr address, char *to, socklen_t size, int flags)
{
    char name[NI_MAXHOST];

    if (flags & NI_NUMERICHOST || find_name(address, name) != OK) {
        if (flags & NI_NAMEREQD)
            return EAI_NONAME;
        inet_ntop(AF_INET, &address, name, sizeof name);
    }
    return give_text(name, to, size);
}

static int give_service(unsigned port, char *to, socklen_t size, int flags)
{
    char number[sizeof "65535"];
    const Service *known =
        flags & NI_NUMERICSERV ? NULL : find_service_at(port, flags & NI_DGRAM ? IPPROTO_UDP : IPPROTO_TCP);

    snprintf(number, sizeof number, "%u", port & UINT16_MAX);
    return give_text(known ? known->name : number, to, size);
}

PUBLIC int getnameinfo(const struct sockaddr *restrict given, socklen_t given_size, char *restrict host,
                       socklen_t host_size, char *restrict service, socklen_t service_size, int flags)
{
    struct sockaddr_in address;
    const bool wants_host = host && host_size > 0, wants_service = service && service_size > 0;

    if (flags & ~KNOWN_FLAGS)
        return EAI_BADFLAGS;
    if (given_size < sizeof address || given->sa_family != AF_INET)
        return EAI_FAMILY;
    memcpy(&address, given, sizeof address);

    const int error = wants_host ? give_host(address.sin_addr, host, host_size, flags) : 0;

    return error || !wants_service ? error : give_service(ntohs(address.sin_port), service, service_size, flags);
}

/* ---- gethostbyname ---- */

/* As h_errno, and what the function gives. */
static int tell_host_error(int error, int *host_error)
{
    switch (error) {
    case EAI_NONAME: *host_error = HOST_NOT_FOUND; return 0;
    case EAI_AGAIN: *host_error = TRY_AGAIN; return EAGAIN;
    case EAI_MEMORY: *host_error = NO_RECOVERY; return ENOMEM;
    default: *host_error = NO_RECOVERY; return EBADMSG;
    }
}

/* In `memory`: the list of addresses, that of other names, which is empty, the addresses, and the name. */
PUBLIC int gethostbyname2_r(const char *name, int family, struct hostent *to, char *memory, size_t size,
                            struct hostent **result, int *host_error)
{
    struct in_addr found[ADDRESSES_MOST];
    int count;

    *result = NULL;
    if (family != AF_INET) { /* the drivers have only IPv4 */
        *host_error = NO_DATA;
        return 0;
    }

    const int error = find_addresses(name, false, found, &count);

    if (error)
        return tell_host_error(error, host_error);

    const size_t skipped = -(uintptr_t)memory % sizeof(char *);
    const size_t lists = ((size_t)count + 2) * sizeof(char *), addresses = (size_t)count * sizeof found[0];

    if (size < skipped + lists + addresses + strlen(name) + 1)
        return ERANGE;

    char **pointers = (char **)(void *)(memory + skipped);
    char *bytes = memory + skipped + lists;

    memcpy(bytes, found, addresses);
    for (int i = 0; i < count; i++)
        pointers[i] = bytes + (size_t)i * sizeof found[0];
    pointers[count] = pointers[count + 1] = NULL;
    *to = (struct hostent){ .h_name = strcpy(bytes + addresses, name), .h_aliases = &pointers[count + 1],
                            .h_addrtype = AF_INET, .h_length = sizeof found[0], .h_addr_list = pointers };
    *result = to;
    return 0;
}
