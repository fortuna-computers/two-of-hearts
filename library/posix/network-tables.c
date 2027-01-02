/* posix.1: the well-known services and protocols, in place of /etc/services and /etc/protocols. */
#include "network.h"
#include "posix.h"

#include <arpa/inet.h>
#include <netdb.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

/* ---- Services ---- */

/* musl's getservbyport has room for names of 15 characters. */
static const Service services[] = {
    { "echo", 7, true, true },      { "discard", 9, true, true },   { "daytime", 13, true, true },
    { "ftp-data", 20, true, false }, { "ftp", 21, true, false },    { "ssh", 22, true, false },
    { "telnet", 23, true, false },  { "smtp", 25, true, false },    { "time", 37, true, true },
    { "domain", 53, true, true },   { "tftp", 69, false, true },    { "http", 80, true, false },
    { "pop3", 110, true, false },   { "ntp", 123, false, true },    { "imap2", 143, true, false },
    { "snmp", 161, true, true },    { "irc", 194, true, true },     { "https", 443, true, true },
    { "submission", 587, true, false }, { "imaps", 993, true, false }, { "pop3s", 995, true, false },
};

enum { SERVICES = sizeof services / sizeof services[0] };

static bool has_protocol(const Service *service, int protocol)
{
    return protocol == 0 || (protocol == IPPROTO_TCP && service->tcp) || (protocol == IPPROTO_UDP && service->udp);
}

const Service *find_service(const char *name, int protocol)
{
    for (int i = 0; i < SERVICES; i++)
        if (strcmp(services[i].name, name) == 0 && has_protocol(&services[i], protocol))
            return &services[i];
    return NULL;
}

const Service *find_service_at(unsigned port, int protocol)
{
    for (int i = 0; i < SERVICES; i++)
        if (services[i].port == port && has_protocol(&services[i], protocol))
            return &services[i];
    return NULL;
}

/* aliases: room for one, NULL. */
static void fill_service(struct servent *to, const Service *service, bool tcp, char **aliases)
{
    *aliases = NULL;
    *to = (struct servent){ .s_name = (char *)service->name, .s_aliases = aliases, .s_port = htons(service->port),
                            .s_proto = tcp ? "tcp" : "udp" };
}

PUBLIC int getservbyname_r(const char *name, const char *protocol, struct servent *to, char *memory, size_t size,
                           struct servent **result)
{
    const int number = !protocol                      ? 0
                       : strcmp(protocol, "tcp") == 0 ? IPPROTO_TCP
                       : strcmp(protocol, "udp") == 0 ? IPPROTO_UDP
                                                      : -1;
    const Service *service = number < 0 ? NULL : find_service(name, number);
    const size_t skipped = -(uintptr_t)memory % sizeof(char *);

    *result = NULL;
    if (!service)
        return ENOENT;
    if (size < skipped + sizeof(char *))
        return ERANGE;
    fill_service(to, service, number == IPPROTO_TCP || (number == 0 && service->tcp), (char **)(void *)(memory + skipped));
    *result = to;
    return 0;
}

/* Each service twice, if it has both. */
static int next_service;

PUBLIC void setservent(int stay_open)
{
    (void)stay_open;
    next_service = 0;
}

PUBLIC void endservent(void)
{
    next_service = 0;
}

PUBLIC struct servent *getservent(void)
{
    static struct servent found;
    static char *aliases;

    while (next_service < 2 * SERVICES) {
        const Service *service = &services[next_service / 2];
        const bool tcp = next_service++ % 2 == 0;

        if (tcp ? service->tcp : service->udp) {
            fill_service(&found, service, tcp, &aliases);
            return &found;
        }
    }
    return NULL;
}

/* ---- Protocols ---- */

static const struct {
    char name[5];
    unsigned char number;
} protocols[] = { { "ip", IPPROTO_IP }, { "icmp", IPPROTO_ICMP }, { "tcp", IPPROTO_TCP }, { "udp", IPPROTO_UDP } };

enum { PROTOCOLS = sizeof protocols / sizeof protocols[0] };

static int next_protocol;

static struct protoent *give_protocol(int i)
{
    static struct protoent found;
    static char *aliases;

    found = (struct protoent){ .p_name = (char *)protocols[i].name, .p_aliases = &aliases, .p_proto = protocols[i].number };
    return &found;
}

PUBLIC void setprotoent(int stay_open)
{
    (void)stay_open;
    next_protocol = 0;
}

PUBLIC void endprotoent(void)
{
    next_protocol = 0;
}

PUBLIC struct protoent *getprotoent(void)
{
    return next_protocol < PROTOCOLS ? give_protocol(next_protocol++) : NULL;
}

PUBLIC struct protoent *getprotobyname(const char *name)
{
    for (int i = 0; i < PROTOCOLS; i++)
        if (strcmp(protocols[i].name, name) == 0)
            return give_protocol(i);
    return NULL;
}

PUBLIC struct protoent *getprotobynumber(int number)
{
    for (int i = 0; i < PROTOCOLS; i++)
        if (protocols[i].number == number)
            return give_protocol(i);
    return NULL;
}
