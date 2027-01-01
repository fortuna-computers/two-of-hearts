/* base2h: connections, those that the program starts and those of visitors. */
#include "network.h"

#include <stdlib.h>
#include <string.h>

#include "address.h"
#include "error-words.h"
#include "network-entry.h"

struct B2hConnection {
    Stream *data;
    Database *settings; /* NULL until it is needed. Then kept, so that it still says "ended" */
    char folder[NETWORK_PATH_SIZE];
};

/* ---- Opening and closing ---- */

Error b2h_network_connect_start(const char *address, uint16_t port, B2hConnection **connection)
{
    char to[ADDRESS_TEXT_SIZE];

    *connection = NULL;
    if (!address_to_text(address, port, to))
        return ERROR_BAD_REQUEST;

    B2hConnection *c = calloc(1, sizeof *c);

    if (!c)
        return ERROR_NO_MEMORY;

    Error e = network_entry_create(TCP, "to", &(DbValue){ .type = DB_TEXT, .text = to }, OPEN_WRITE, c->folder,
                                   &c->data);

    if (e != OK) {
        free(c);
        return e;
    }
    *connection = c;
    return OK;
}

static Error wait_connected(B2hConnection *c, uint32_t limit_ms)
{
    Wait wait = { .handle = HANDLE(c->data), .wanted = WAIT_WRITE };
    B2hConnectionInfo info;
    Error e = res2h_wait(&wait, 1, limit_ms);

    if (e == OK)
        e = b2h_network_info(c, &info);
    if (e != OK)
        return e;
    return info.state == B2H_OPEN ? OK : info.state == B2H_FAILED ? info.error : ERROR_GONE;
}

Error b2h_network_connect(const char *address, uint16_t port, B2hConnection **connection, uint32_t limit_ms)
{
    Error e = b2h_network_connect_start(address, port, connection);

    if (e != OK)
        return e;
    e = wait_connected(*connection, limit_ms);
    if (e != OK) {
        b2h_network_close(*connection);
        *connection = NULL;
    }
    return e;
}

Error connection_of_visitor(const char *folder, B2hConnection **connection)
{
    char path[NETWORK_PATH_SIZE];
    B2hConnection *c = calloc(1, sizeof *c);

    *connection = NULL;
    if (!c)
        return ERROR_NO_MEMORY;
    strcpy(c->folder, folder);
    network_entry_path(folder, "data", path);

    Error e = res2h_stream_open(path, OPEN_WRITE, &c->data, 0);

    if (e != OK) {
        free(c);
        return e;
    }
    *connection = c;
    return OK;
}

/* The folder of a connection whose `data` was opened by this path. false: it isn't such a path. */
static bool folder_of(const char *path, char folder[NETWORK_PATH_SIZE])
{
    static const char all[] = TCP "/", data[] = "/data";
    size_t length = strlen(path);

    if (length < sizeof all - 1 + sizeof data || strncmp(path, all, sizeof all - 1) != 0 ||
        strcmp(path + length - (sizeof data - 1), data) != 0)
        return false;

    size_t folder_length = length - (sizeof data - 1);
    const char *name = path + sizeof all - 1;

    /* Its `settings` must fit too. */
    if (folder_length + sizeof "/settings" > NETWORK_PATH_SIZE || memchr(name, '/', folder_length - (sizeof all - 1)))
        return false;
    memcpy(folder, path, folder_length);
    folder[folder_length] = '\0';
    return true;
}

Error b2h_network_take(const char *path, B2hConnection **connection)
{
    char opened[NETWORK_PATH_SIZE];
    Res2hInfo info = { .path = opened, .path_size = sizeof opened };
    B2hConnection *c = calloc(1, sizeof *c);

    *connection = NULL;
    if (!c)
        return ERROR_NO_MEMORY; /* before it is taken, so it stays */

    Error e = res2h_stream_open(path, OPEN_WRITE, &c->data, 0);

    if (e != OK) {
        free(c);
        return e;
    }
    e = res2h_info(HANDLE(c->data), &info);
    /* ERROR_BAD_REQUEST: the path doesn't fit, so it is none of these. */
    if (e == ERROR_BAD_REQUEST || (e == OK && !folder_of(opened, c->folder)))
        e = ERROR_WRONG_TYPE;
    if (e != OK) {
        b2h_network_close(c);
        return e;
    }
    *connection = c;
    return OK;
}

void b2h_network_close(B2hConnection *connection)
{
    if (!connection)
        return;
    res2h_stream_close(connection->data);
    if (connection->settings)
        res2h_db_close(connection->settings);
    free(connection);
}

Handle *b2h_network_handle(B2hConnection *connection)
{
    return HANDLE(connection->data);
}

/* ---- Sending and receiving ---- */

Error b2h_network_send(B2hConnection *connection, const void *from, size_t size, size_t *sent, uint32_t limit_ms)
{
    return res2h_stream_write(connection->data, from, size, sent, limit_ms);
}

Error b2h_network_receive(B2hConnection *connection, void *to, size_t size, size_t *got, uint32_t limit_ms)
{
    return res2h_stream_read(connection->data, to, size, got, limit_ms);
}

/* ---- Settings ---- */

/* ERROR_GONE: somebody removed the connection before. */
static Error open_settings(B2hConnection *c, Database **settings)
{
    char path[NETWORK_PATH_SIZE];
    Database *first = NULL;

    *settings = __atomic_load_n(&c->settings, __ATOMIC_ACQUIRE);
    if (*settings)
        return OK;
    network_entry_path(c->folder, "settings", path);

    Error e = res2h_db_open(path, OPEN_WRITE, settings, NULL, 0);

    if (e != OK)
        return e == ERROR_FILE_NOT_FOUND ? ERROR_GONE : e;
    if (!__atomic_compare_exchange_n(&c->settings, &first, *settings, false, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE)) {
        res2h_db_close(*settings); /* another thread was faster */
        *settings = first;
    }
    return OK;
}

/* Missing is "" and 0. */
static Error read_address(Database *settings, const char *key, B2hAddress *address)
{
    char text[sizeof address->address + sizeof "[]:65535"] = "";
    Error e = res2h_db_get_text(settings, key, text, sizeof text, NULL);

    address_from_text(text, address);
    return e == ERROR_NOT_FOUND ? OK : e;
}

static B2hConnectionState state_of(const char *text)
{
    static const char *const names[] = {
        [B2H_CONNECTING] = "connecting", [B2H_OPEN] = "open", [B2H_ENDED] = "ended", [B2H_FAILED] = "failed",
    };

    for (size_t i = 0; i < sizeof names / sizeof names[0]; i++)
        if (strcmp(text, names[i]) == 0)
            return (B2hConnectionState)i;
    return B2H_ENDED;
}

Error b2h_network_info(B2hConnection *connection, B2hConnectionInfo *info)
{
    char text[64];
    Database *settings;
    Error e = open_settings(connection, &settings);

    *info = (B2hConnectionInfo){ .state = B2H_ENDED };
    if (e != OK)
        return e == ERROR_GONE ? OK : e;
    e = res2h_db_get_text(settings, "state", text, sizeof text, NULL);
    if (e != OK)
        return e;
    info->state = state_of(text);
    if (info->state == B2H_FAILED) {
        e = res2h_db_get_text(settings, "error", text, sizeof text, NULL);
        if (e == ERROR_NOT_FOUND) /* removed in between */
            info->state = B2H_ENDED;
        else if (e == OK)
            info->error = error_from_words(text);
        else
            return e;
    }
    e = read_address(settings, "from", &info->here);
    return e == OK ? read_address(settings, "address", &info->there) : e;
}

/* Under the connection's lock, since the threads that use `settings` share the changes that aren't saved. */
static Error change(B2hConnection *c, const char *key, bool value)
{
    Database *settings;
    Error e = open_settings(c, &settings);

    if (e == OK)
        e = res2h_lock(HANDLE(settings), FOREVER, NULL);
    if (e != OK)
        return e;
    e = res2h_db_set_bool(settings, key, value);
    if (e == OK)
        e = res2h_flush(HANDLE(settings), NULL);
    if (e != OK)
        res2h_db_undo(settings);
    res2h_unlock(HANDLE(settings));
    return e;
}

Error b2h_network_set_option(B2hConnection *connection, B2hNetworkOption option, bool on)
{
    switch (option) {
    case B2H_KEEPALIVE: return change(connection, "keepalive", on);
    case B2H_NO_DELAY: return change(connection, "no_delay", on);
    }
    return ERROR_BAD_REQUEST;
}

Error b2h_network_end_sending(B2hConnection *connection)
{
    return change(connection, "sending", false);
}
