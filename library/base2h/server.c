/* base2h: servers, whose visitors are connections. */
#include "network.h"

#include <stdlib.h>
#include <string.h>

#include "address.h"
#include "network-entry.h"
#include "waiting.h"

#define MESSAGE_SIZE 128 /* "10.0.0.5:53124 /net/tcp/connections/7" */

struct B2hServer {
    Stream *data;
};

Error b2h_network_serve(const char *address, uint16_t port, B2hServer **server)
{
    char from[ADDRESS_TEXT_SIZE], folder[NETWORK_PATH_SIZE];
    DbValue value = { .type = DB_INT, .integer = port };

    *server = NULL;
    /* Port 0 would be any free one, and no function tells which. */
    if (port == 0 || (address && !address_to_text(address, port, from)))
        return ERROR_BAD_REQUEST;
    if (address)
        value = (DbValue){ .type = DB_TEXT, .text = from };

    B2hServer *s = malloc(sizeof *s);

    if (!s)
        return ERROR_NO_MEMORY;

    Error e = network_entry_create(TCP, address ? "from" : "port", &value, OPEN_READ, folder, &s->data);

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

/* The folder of the next one. */
static Error read_visitor(B2hServer *server, char folder[NETWORK_PATH_SIZE], uint32_t limit_ms)
{
    char message[MESSAGE_SIZE];
    size_t got;
    Error e = res2h_stream_read(server->data, message, sizeof message - 1, &got, limit_ms);

    if (e != OK)
        return e;
    message[got] = '\0';

    const char *space = strchr(message, ' ');

    if (!space || strlen(space + 1) + sizeof "/settings" > NETWORK_PATH_SIZE)
        return ERROR_OTHER_VERSION; /* of the kernel, which writes another message */
    strcpy(folder, space + 1);
    return OK;
}

Error b2h_network_visitor(B2hServer *server, B2hConnection **visitor, uint32_t limit_ms)
{
    char folder[NETWORK_PATH_SIZE];
    Limit limit;
    Error e = limit_start(&limit, limit_ms);

    *visitor = NULL;
    if (e != OK)
        return e;
    for (;;) {
        e = read_visitor(server, folder, limit_left(&limit));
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
