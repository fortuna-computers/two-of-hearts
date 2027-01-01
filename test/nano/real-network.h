/* The network that the tests join: bringup/wifi/network.txt, whose first line is the name and second the
 * password. Never put them in a message: the log is kept. */
#ifndef REAL_NETWORK_H
#define REAL_NETWORK_H

#include <string.h>

#include "test.h"

/* The build puts it only in the tests that need it, never in the kernel. */
static const char network_file[] = {
#if __has_include("../../bringup/wifi/network.txt")
#embed "../../bringup/wifi/network.txt" suffix(,)
#endif
    '\0'
};

static char name[33], password[65];

/* False without the file. */
static inline bool read_network(void)
{
    const char *second = strchr(network_file, '\n');

    if (!second)
        return false;
    second++;
    size_t length = strcspn(network_file, "\r\n"), password_length = strcspn(second, "\r\n");
    if (length == 0 || length >= sizeof name || password_length == 0 || password_length >= sizeof password) {
        CHECK(!"network.txt has a name and a password that fit");
        return false;
    }
    memcpy(name, network_file, length);
    memcpy(password, second, password_length);
    return true;
}

#endif
