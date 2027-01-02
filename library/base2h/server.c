/* base2h: servers, whose visitors are connections. */
#include "network.h"

#include <stdlib.h>

#include "address.h"
#include "connection.h"
#include "network-entry.h"
#include "waiting.h"

struct B2hServer {
    Stream *data;
};

Error b2h_network_serve(const char *address, uint16_t port, B2hServer **server)
{
    char from[ADDRESS_TEXT_SIZE], folder[NETWORK_PATH_SIZE];

    *server = NULL;
    /* Port 0 would be any free one, and no function tells which. */
    if (port == 0 || (address && !address_to_text(address, port, from)))
        return ERROR_BAD_REQUEST;

    B2hServer *s = malloc(sizeof *s);

    if (!s)
        return ERROR_NO_MEMORY;

    const NetworkEntry wanted = { .from = address ? from : NULL, .port = port };
    Error e = network_entry_create(TCP, &wanted, OPEN_READ, folder, &s->data);

    if (e != OK) {
        free(s);
        return e;
    }
    *server = s;
    return OK;
}

void b2h_network_serve_end(B2hServer *server)
{
    if (!server)
        return;
    res2h_stream_close(server->data);
    free(server);
}

Handle *b2h_network_serve_handle(B2hServer *server)
{
    return HANDLE(server->data);
}

/* ---- Visitors ---- */

Error b2h_network_visitor(B2hServer *server, B2hConnection **visitor, uint32_t limit_ms)
{
    char folder[NETWORK_PATH_SIZE];
    Limit limit;
    Error e = limit_start(&limit, limit_ms);

    *visitor = NULL;
    if (e != OK)
        return e;
    for (;;) {
        e = network_entry_visitor(server->data, folder, NULL, limit_left(&limit));
        if (e != OK)
            return e;
        e = connection_of_visitor(folder, visitor);
        if (e == OK)
            return OK;
        /* One that the kernel has closed since nobody took it, or that another program took, is left out. */
        if (e != ERROR_FILE_NOT_FOUND && e != ERROR_IN_USE) {
            res2h_remove(folder); /* nobody will take it now */
            return e;
        }
    }
}
