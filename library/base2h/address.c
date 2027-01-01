/* base2h: addresses of the network, and the addresses of a name. */
#include "address.h"

#define _DEFAULT_SOURCE /* stpcpy isn't in standard C */
#include <stdlib.h>
#include <string.h>

#include "../res2h/res2h.h"

#define NAMES "/net/names/"
#define DIGITS "0123456789"

char *write_number(char *to, unsigned number)
{
    char digits[10];
    int count = 0;

    do
        digits[count++] = (char)('0' + number % 10);
    while ((number /= 10) > 0);
    while (count > 0)
        *to++ = digits[--count];
    *to = '\0';
    return to;
}

bool address_to_text(const char *address, uint16_t port, char text[ADDRESS_TEXT_SIZE])
{
    size_t length = address ? strlen(address) : 0;
    bool v6 = length > 0 && strchr(address, ':');

    if (length == 0 || length + sizeof "[]:65535" > ADDRESS_TEXT_SIZE || strchr(address, '/'))
        return false;
    text = stpcpy(stpcpy(text, v6 ? "[" : ""), address);
    write_number(stpcpy(text, v6 ? "]:" : ":"), port);
    return true;
}

void address_from_text(const char *text, B2hAddress *address)
{
    const char *colon = strrchr(text, ':');
    bool v6 = *text == '[';
    const char *start = text + v6, *end = colon - v6;

    address->address[0] = '\0';
    address->port = 0;
    if (!colon || end < start || (size_t)(end - start) >= sizeof address->address)
        return;
    memcpy(address->address, start, (size_t)(end - start));
    address->address[end - start] = '\0';
    address->port = (uint16_t)strtoul(colon + 1, NULL, 10);
}

bool address_is_number(const char *address)
{
    if (strchr(address, ':'))
        return strlen(address) < sizeof((B2hAddress *)0)->address &&
               address[strspn(address, DIGITS "abcdefABCDEF:")] == '\0';
    for (int i = 0; i < 4; i++) {
        size_t digits = strspn(address, DIGITS);

        if (digits < 1 || digits > 3 || (digits > 1 && *address == '0') || atoi(address) > 255 ||
            address[digits] != (i < 3 ? '.' : '\0'))
            return false;
        address += digits + 1;
    }
    return true;
}

/* ---- Names ---- */

static bool is_name(const char *name)
{
    return name && *name && strlen(name) < ADDRESS_TEXT_SIZE && !strpbrk(name, "/:") && strcmp(name, ".") != 0 &&
           strcmp(name, "..") != 0;
}

static Error read_list(Database *db, B2hAddress *list, int most, int *count)
{
    Error e = OK;

    while (*count < most && e == OK) {
        char key[24];
        B2hAddress *next = &list[*count];

        write_number(stpcpy(key, "addresses/"), (unsigned)*count);
        e = res2h_db_get_text(db, key, next->address, sizeof next->address, NULL);
        if (e == OK) {
            next->port = 0;
            (*count)++;
        }
    }
    return e == ERROR_NOT_FOUND ? OK : e;
}

Error b2h_network_addresses(const char *name, B2hAddress *list, int most, int *count, uint32_t limit_ms)
{
    char path[sizeof NAMES + ADDRESS_TEXT_SIZE];
    Database *db;

    *count = 0;
    if (name && address_is_number(name)) { /* the kernel would look for its name */
        if (most > 0) {
            strcpy(list->address, name);
            list->port = 0;
            *count = 1;
        }
        return OK;
    }
    if (!is_name(name))
        return ERROR_BAD_REQUEST;
    strcpy(stpcpy(path, NAMES), name);

    Error e = res2h_db_open(path, OPEN_READ, &db, NULL, limit_ms);

    if (e != OK)
        return e == ERROR_FILE_BAD_NAME ? ERROR_BAD_REQUEST : e;
    e = read_list(db, list, most, count);
    res2h_db_close(db);
    return e;
}
