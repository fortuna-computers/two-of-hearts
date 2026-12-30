/* The network's names: searches with lwIP's DNS. All of a search happens in lwIP's thread, also when
 * lwIP knows the answer at once, so that the event never comes in the thread of the caller. */
#include <string.h>
#include <strings.h>

#include "lwip/dns.h"
#include "network_internal.h"

#define SEARCHES DNS_TABLE_SIZE /* as many as lwIP can do at once */
#define ADDRESSES DNS_MAX_HOST_IP
#define NAME_MAX_LENGTH 253 /* of a name in DNS */

/* lwIP can't give a search up, so its place is free only when lwIP answers, which it always does,
 * once. */
typedef struct {
    bool taken;
    bool given_up;
    Device *device;
    void *owner;
    char *name; /* from mem_alloc, until lwIP has been asked */
} Search;

static Search searches[SEARCHES]; /* network_lock covers it */

void network_names_cancel(const void *owner)
{
    for (int i = 0; i < SEARCHES; i++)
        if (searches[i].taken && searches[i].owner == owner)
            searches[i].given_up = true;
}

void network_names_cancel_all(void)
{
    for (int i = 0; i < SEARCHES; i++)
        searches[i].given_up = true;
}

/* ---- In lwIP's thread ---- */

/* The unused places of the list are zeros. */
static void answer(Search *s, Error error, const ip_addr_t list[ADDRESSES])
{
    NetworkAddress found[ADDRESSES];
    unsigned count = 0;

    for (int i = 0; error == OK && i < ADDRESSES; i++)
        if (!ip_addr_isany(&list[i]))
            found[count++] = network_from_lwip(&list[i], 0);

    lock(&network_lock);
    s->taken = false;
    if (!s->given_up)
        network_address_found_event(s->device, s->owner, error, found, count);
    unlock(&network_lock);
}

/* lwIP doesn't say why it found nothing. */
static Error reason_of_nothing(void)
{
    if (network_online())
        for (u8_t i = 0; i < DNS_MAX_SERVERS; i++)
            if (!ip_addr_isany(dns_getserver(i)))
                return ERROR_NETWORK_NOT_FOUND;
    return ERROR_NETWORK_UNREACHABLE;
}

static void answered(const char *name, const ip_addr_t *list, void *arg)
{
    (void)name;
    answer(arg, list ? OK : reason_of_nothing(), list);
}

/* A name that needs no name server. */
static bool is_local(const char *name)
{
    ip_addr_t address;

    return strcmp(name, "localhost") == 0 || ipaddr_aton(name, &address);
}

static void ask(void *arg)
{
    Search *s = arg;
    char *name = s->name;
    ip_addr_t list[ADDRESSES] = { 0 };
    err_t e = ERR_VAL; /* lwIP's own for "no name server" */

    /* Without a connection lwIP would ask in vain for many seconds. */
    if (is_local(name) || network_online())
        e = dns_gethostbyname_addrtype_n(name, list, ADDRESSES, answered, s,
                                         LWIP_DNS_ADDRTYPE_IPV4);
    mem_free(name);
    if (e == ERR_OK)
        answer(s, OK, list);
    else if (e == ERR_MEM)
        answer(s, ERROR_NO_MEMORY, list);
    else if (e != ERR_INPROGRESS)
        answer(s, reason_of_nothing(), list);
}

/* ---- The call ---- */

static Search *take_place(Device *d, void *owner, char *name)
{
    Search *s = NULL;

    lock(&network_lock);
    for (int i = 0; i < SEARCHES && !s; i++)
        if (!searches[i].taken) {
            s = &searches[i];
            *s = (Search){ .taken = true, .device = d, .owner = owner, .name = name };
        }
    unlock(&network_lock);
    return s;
}

Error network_names_find_address(Device *d, const char *name, void *owner)
{
    size_t length = strnlen(name, NAME_MAX_LENGTH + 1);

    if (length == 0 || length > NAME_MAX_LENGTH)
        return ERROR_BAD_REQUEST;
    if (strcasecmp(name, "localhost") == 0)
        name = "localhost"; /* lwIP knows it only like this */

    char *copy = mem_alloc(length + 1);
    if (!copy)
        return ERROR_NO_MEMORY;
    memcpy(copy, name, length + 1);

    Search *s = take_place(d, owner, copy);
    if (s && tcpip_callback(ask, s) == ERR_OK)
        return OK;
    if (s) {
        lock(&network_lock);
        s->taken = false;
        unlock(&network_lock);
    }
    mem_free(copy);
    return ERROR_NO_MEMORY;
}
