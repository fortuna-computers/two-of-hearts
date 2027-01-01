/* base2h: Wi-Fi, through the databases of /net/wifi: doc/internals/net.md "Wi-Fi". */
#include "wifi.h"

#define _DEFAULT_SOURCE /* stpcpy isn't in standard C */
#include <stdlib.h>
#include <string.h>

#include "../res2h/res2h.h"
#include "error-words.h"
#include "key-text.h"
#include "waiting.h"

#define NEARBY "/net/wifi/nearby"
#define KNOWN "/net/wifi/known"

#define NAME_MOST 32                                 /* bytes of a network's name */
#define KEY_SIZE (2 * NAME_MOST + sizeof "/needs_password") /* the longest field */

/* The key of the network, or, with a field such as "/state", of a value of it. False: no network has such a name. */
static bool network_key(const char *name, const char *field, char key[KEY_SIZE])
{
    if (!name || !*name || strnlen(name, NAME_MOST + 1) > NAME_MOST)
        return false;
    key_text_write(name, key);
    strcat(key, field);
    return true;
}

/* ---- Searching ---- */

struct B2hWifiSearch {
    Database *nearby; /* the computer searches while it is open */
    Stream *changes;
    bool listed;
};

Error b2h_wifi_search_open(B2hWifiSearch **search)
{
    B2hWifiSearch *s = calloc(1, sizeof *s);

    *search = NULL;
    if (!s)
        return ERROR_NO_MEMORY;

    Error e = res2h_db_open(NEARBY, OPEN_READ, &s->nearby, NULL, 0);

    /* Before the first list, so that no change is missed. */
    if (e == OK)
        e = res2h_db_subscribe(s->nearby, "", &s->changes);
    if (e != OK) {
        b2h_wifi_search_close(s);
        return e;
    }
    *search = s;
    return OK;
}

/* Waits for the first message, if there is a limit, and takes all that there are. */
static Error take_changes(Stream *changes, uint32_t limit_ms)
{
    Error e = res2h_stream_read(changes, NULL, 0, NULL, limit_ms);

    while (e == OK)
        e = res2h_stream_read(changes, NULL, 0, NULL, 0);
    return e == ERROR_TIME_LIMIT ? OK : e;
}

/* ERROR_NOT_FOUND: it has just gone. */
static Error read_network(Database *nearby, B2hWifiNetwork *network)
{
    char key[KEY_SIZE];
    int64_t signal;

    if (!network_key(network->name, "/signal", key))
        return ERROR_NOT_FOUND;

    Error e = res2h_db_get_int(nearby, key, &signal);

    if (e != OK)
        return e;
    network->signal = (int)signal;
    network_key(network->name, "/needs_password", key);
    return res2h_db_get_bool(nearby, key, &network->needs_password);
}

static Error read_networks(Database *nearby, B2hWifiNetwork *list, int most, int *count)
{
    Keys *keys;
    Error e = res2h_db_keys_start(nearby, "", &keys);

    if (e != OK)
        return e;
    while (e == OK && *count < most) {
        B2hWifiNetwork *network = &list[*count];
        DbValue value = { 0 };

        e = res2h_db_keys_next(keys, network->name, sizeof network->name, &value);
        if (e != OK)
            break;
        e = read_network(nearby, network);
        if (e == OK)
            ++*count;
        else if (e == ERROR_NOT_FOUND)
            e = OK;
    }
    res2h_db_keys_end(keys);
    return e == ERROR_KEYS_END ? OK : e;
}

Error b2h_wifi_search_list(B2hWifiSearch *search, B2hWifiNetwork *list, int most, int *count, uint32_t limit_ms)
{
    Error e;

    *count = 0;
    if (!search->listed) {
        e = take_changes(search->changes, 0);
    } else {
        /* A first read of its own, to tell a limit that passed from a change. */
        e = res2h_stream_read(search->changes, NULL, 0, NULL, limit_ms);
        if (e == OK)
            e = take_changes(search->changes, 0);
    }
    if (e != OK)
        return e;
    search->listed = true;
    return read_networks(search->nearby, list, most, count);
}

void b2h_wifi_search_close(B2hWifiSearch *search)
{
    if (!search)
        return;
    if (search->changes)
        res2h_stream_close(search->changes);
    if (search->nearby)
        res2h_db_close(search->nearby);
    free(search);
}

Handle *b2h_wifi_search_handle(B2hWifiSearch *search)
{
    return HANDLE(search->changes);
}

/* ---- Joining ---- */

/* Adds the network, or gives it another password, which joins it. */
static Error start_joining(Database *known, const char *name, const char *password)
{
    char key[KEY_SIZE];

    network_key(name, "", key);

    Error e = res2h_db_set_empty(known, key, DB_OBJECT);

    if (e == OK && password && *password) {
        network_key(name, "/password", key);
        e = res2h_db_set_text(known, key, password);
    }
    return e == OK ? res2h_flush(HANDLE(known), NULL) : e;
}

/* The error that the kernel gave for a join that failed. */
static Error why_failed(Database *known, const char *name)
{
    char key[KEY_SIZE], words[64];

    network_key(name, "/error", key);

    Error e = res2h_db_get_text(known, key, words, sizeof words, NULL);

    return e == OK ? error_from_words(words) : e;
}

/* Until its state isn't "joining". */
static Error wait_joined(Database *known, Stream *changes, const char *name, const Limit *limit)
{
    char key[KEY_SIZE], state[16];

    network_key(name, "/state", key);
    for (;;) {
        Error e = res2h_db_get_text(known, key, state, sizeof state, NULL);

        if (e != OK)
            return e;
        if (strcmp(state, "connected") == 0)
            return OK;
        if (strcmp(state, "failed") == 0)
            return why_failed(known, name);
        if (strcmp(state, "joining") != 0)
            return ERROR_WIFI_NOT_IN_RANGE; /* "away" */
        e = res2h_stream_read(changes, NULL, 0, NULL, limit_left(limit));
        if (e != OK)
            return e;
    }
}

Error b2h_wifi_join(const char *name, const char *password, uint32_t limit_ms)
{
    char key[KEY_SIZE];
    Database *known;
    Stream *changes;
    Limit limit;

    if (!network_key(name, "", key))
        return ERROR_BAD_REQUEST;

    Error e = limit_start(&limit, limit_ms);

    if (e == OK)
        e = res2h_db_open(KNOWN, OPEN_WRITE, &known, NULL, limit_ms);
    if (e != OK)
        return e;
    e = res2h_db_subscribe(known, key, &changes);
    if (e == OK) {
        e = start_joining(known, name, password);
        if (e == OK)
            e = wait_joined(known, changes, name, &limit);
        res2h_stream_close(changes);
    }
    res2h_db_undo(known); /* what a failed save left */
    res2h_db_close(known);
    return e;
}

/* ---- Forgetting ---- */

Error b2h_wifi_forget(const char *name)
{
    char key[KEY_SIZE];
    Database *known;

    if (!network_key(name, "", key))
        return ERROR_BAD_REQUEST;

    Error e = res2h_db_open(KNOWN, OPEN_WRITE, &known, NULL, 0);

    if (e != OK)
        return e;
    e = res2h_db_remove(known, key);
    if (e == OK)
        e = res2h_flush(HANDLE(known), NULL);
    res2h_db_undo(known);
    res2h_db_close(known);
    return e;
}
