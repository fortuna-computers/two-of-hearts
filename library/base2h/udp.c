/* base2h: UDP. */
#include "network.h"

#define _DEFAULT_SOURCE /* stpcpy isn't in standard C */
#include <stdlib.h>
#include <string.h>

#include "address.h"
#include "network-entry.h"

#define SERVER "/net/udp/server/"
#define SERVER_SIZE (sizeof SERVER + sizeof "65535") /* with the "/" after the port */

struct B2hUdp {
    Stream *data;
    char server[SERVER_SIZE]; /* "/net/udp/server/5000": where its messages are sent from */

    /* The last address that it sent to stays open. Its lock, that of `data`, covers both. */
    Stream *last;
    char last_to[ADDRESS_TEXT_SIZE];
};

/* Learns which port it has. */
static Error read_port(const char *folder, char server[SERVER_SIZE])
{
    char path[NETWORK_PATH_SIZE];
    Database *settings;
    int64_t port;

    network_entry_path(folder, "settings", path);

    Error e = res2h_db_open(path, OPEN_READ, &settings, NULL, 0);

    if (e != OK)
        return e;
    e = res2h_db_get_int(settings, "port", &port);
    res2h_db_close(settings);
    if (e == OK)
        write_number(stpcpy(server, SERVER), (unsigned)port);
    return e;
}

Error b2h_udp_open(uint16_t port, B2hUdp **udp)
{
    char folder[NETWORK_PATH_SIZE];
    B2hUdp *u = calloc(1, sizeof *u);

    *udp = NULL;
    if (!u)
        return ERROR_NO_MEMORY;

    Error e = network_entry_create(UDP, "port", &(DbValue){ .type = DB_INT, .integer = port }, OPEN_READ, folder,
                                   &u->data);

    if (e == OK) {
        e = read_port(folder, u->server);
        if (e != OK)
            res2h_stream_close(u->data);
    }
    if (e != OK) {
        free(u);
        return e;
    }
    *udp = u;
    return OK;
}

void b2h_udp_close(B2hUdp *udp)
{
    if (!udp)
        return;
    if (udp->last)
        res2h_stream_close(udp->last);
    res2h_stream_close(udp->data);
    free(udp);
}

Handle *b2h_udp_handle(B2hUdp *udp)
{
    return HANDLE(udp->data);
}

/* Makes `last` the stream to this address. With the lock. */
static Error open_last(B2hUdp *u, const char *to)
{
    char path[SERVER_SIZE + ADDRESS_TEXT_SIZE];

    if (u->last && strcmp(u->last_to, to) == 0)
        return OK;
    if (u->last)
        res2h_stream_close(u->last);
    u->last = NULL;
    strcpy(stpcpy(stpcpy(path, u->server), "/"), to);

    Error e = res2h_stream_open(path, OPEN_WRITE, &u->last, 0);

    if (e == ERROR_FILE_NOT_FOUND) /* an address that isn't in numbers, or nobody has the port any more */
        return res2h_exists(u->server) ? ERROR_BAD_REQUEST : ERROR_GONE;
    if (e == OK)
        strcpy(u->last_to, to);
    return e;
}

Error b2h_udp_send(B2hUdp *udp, const B2hAddress *to, const void *from, size_t size, uint32_t limit_ms)
{
    char text[ADDRESS_TEXT_SIZE];

    if (to->port == 0 || !address_to_text(to->address, to->port, text))
        return ERROR_BAD_REQUEST;

    Error e = res2h_lock(HANDLE(udp->data), limit_ms, NULL);

    if (e != OK)
        return e;
    e = open_last(udp, text);
    if (e == OK)
        e = res2h_stream_write(udp->last, from, size, NULL, limit_ms);
    res2h_unlock(HANDLE(udp->data));
    return e;
}

Error b2h_udp_receive(B2hUdp *udp, B2hAddress *sender, void *to, size_t size, size_t *got, uint32_t limit_ms)
{
    char text[SENDER_SIZE];
    Error e = res2h_stream_read_from(udp->data, to, size, got, text, sizeof text, limit_ms);

    if (e == OK && sender)
        address_from_text(text, sender);
    return e;
}
