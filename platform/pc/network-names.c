/* The emulator's names. Linux's searches wait for the PC's name server, perhaps for long, so each
 * has a thread of its own, which nobody waits for: giving a search up only marks it. */
#include <arpa/inet.h>
#include <errno.h>
#include <netdb.h>
#include <netinet/in.h>
#include <pthread.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/socket.h>

#include "log.h"
#include "network_internal.h"
#include "platform.h"

#define SEARCHES 8
#define SEARCH_STACK (256 * 1024)
#define NAME_MAX_LENGTH 253 /* of a name in DNS */
#define ADDRESSES 8

typedef struct {
    void *owner;
    bool given_up;
    bool offline;                   /* without a connection, and not to be answered */
    bool by_address;                /* looks for the name of address */
    NetworkAddress address;
    char name[NAME_MAX_LENGTH + 1]; /* to look up, if not by_address */
} Search;

/* The running ones, including those given up. network_lock covers it. */
static Search *searches[SEARCHES];

void network_names_cancel(const void *owner)
{
    for (int i = 0; i < SEARCHES; i++)
        if (searches[i] && searches[i]->owner == owner)
            searches[i]->given_up = true;
}

void network_names_cancel_all(void)
{
    for (int i = 0; i < SEARCHES; i++)
        if (searches[i])
            searches[i]->given_up = true;
}

/* ---- A search's thread ---- */

static Error search_error(int result, const char *what)
{
    if (result == EAI_NONAME || result == EAI_NODATA)
        return ERROR_NETWORK_NOT_FOUND;
    log_error("network", "looking up %s: %s", what,
              result == EAI_SYSTEM ? strerror(errno) : gai_strerror(result));
    return ERROR_NETWORK_UNREACHABLE;
}

static Error look_up_name(const char *name, NetworkAddress *list, unsigned *count)
{
    const struct addrinfo hints = { .ai_family = AF_INET, .ai_socktype = SOCK_STREAM };
    struct addrinfo *found;
    int result = getaddrinfo(name, NULL, &hints, &found);

    if (result != 0)
        return search_error(result, name);
    for (struct addrinfo *a = found; a && *count < ADDRESSES; a = a->ai_next) {
        const struct sockaddr_in *s = (const struct sockaddr_in *)a->ai_addr;

        list[*count] = (NetworkAddress){ 0 };
        memcpy(list[(*count)++].bytes, &s->sin_addr, 4);
    }
    freeaddrinfo(found);
    return OK;
}

static Error look_up_address(const NetworkAddress *address, char *name, size_t size)
{
    struct sockaddr_in s = { .sin_family = AF_INET };

    memcpy(&s.sin_addr, address->bytes, 4);
    int result = getnameinfo((struct sockaddr *)&s, sizeof s, name, (socklen_t)size, NULL, 0,
                             NI_NAMEREQD);
    return result == 0 ? OK : search_error(result, "an address's name");
}

static void *run_search(void *arg)
{
    Search *s = arg;
    NetworkAddress list[ADDRESSES];
    char name[NI_MAXHOST];
    unsigned count = 0;
    Error error = ERROR_NETWORK_UNREACHABLE;

    pthread_setname_np(pthread_self(), "network-name");
    if (!s->offline)
        error = s->by_address ? look_up_address(&s->address, name, sizeof name)
                              : look_up_name(s->name, list, &count);

    lock(&network_lock);
    for (int i = 0; i < SEARCHES; i++)
        if (searches[i] == s)
            searches[i] = NULL;
    if (!s->given_up) {
        if (s->by_address)
            network_name_found_event(network_device, s->owner, error,
                                     error == OK ? name : NULL);
        else
            network_address_found_event(network_device, s->owner, error, list, count);
    }
    unlock(&network_lock);
    free(s);
    return NULL;
}

/* ---- The calls ---- */

/* With the lock held. */
static bool start_thread(Search *s)
{
    pthread_attr_t attr;
    pthread_t id;

    pthread_attr_init(&attr);
    pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_DETACHED);
    pthread_attr_setstacksize(&attr, SEARCH_STACK);
    int error = pthread_create(&id, &attr, run_search, s);
    pthread_attr_destroy(&attr);
    if (error)
        log_error("network", "cannot start a search: %s", strerror(error));
    return !error;
}

/* Takes over s, which may be NULL. local: it can be answered without a connection. */
static Error start_search(Search *s, bool local)
{
    Error e = ERROR_NO_MEMORY;

    if (!s)
        return e;
    lock(&network_lock);
    s->offline = !local && !network_online();
    for (int i = 0; i < SEARCHES && e != OK; i++)
        if (!searches[i]) {
            searches[i] = s;
            if (start_thread(s))
                e = OK;
            else
                searches[i] = NULL;
        }
    unlock(&network_lock);
    if (e != OK)
        free(s);
    return e;
}

static Search *new_search(void *owner)
{
    Search *s = malloc(sizeof *s);

    if (s)
        *s = (Search){ .owner = owner };
    return s;
}

/* A name that needs no name server. */
static bool is_local(const char *name)
{
    struct in_addr address;

    return strcasecmp(name, "localhost") == 0 || inet_pton(AF_INET, name, &address) == 1;
}

Error network_names_find_address(Device *d, const char *name, void *owner)
{
    size_t length = strnlen(name, NAME_MAX_LENGTH + 1);

    (void)d;
    if (length == 0 || length > NAME_MAX_LENGTH)
        return ERROR_BAD_REQUEST;

    Search *s = new_search(owner);
    if (s)
        memcpy(s->name, name, length);
    return start_search(s, is_local(name));
}

Error network_names_find_name(Device *d, const NetworkAddress *address, void *owner)
{
    (void)d;
    if (address->v6)
        return ERROR_NOT_SUPPORTED;

    Search *s = new_search(owner);
    if (s) {
        s->by_address = true;
        s->address = *address;
    }
    return start_search(s, address->bytes[0] == 127);
}
