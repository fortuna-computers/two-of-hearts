/* base2h: what the databases of /dev/bluetooth share. */
#include "bluetooth-entry.h"

#define _DEFAULT_SOURCE /* strnlen isn't in standard C */
#include <string.h>

bool bluetooth_address_key(const char *address, char key[BLUETOOTH_ADDRESS_SIZE])
{
    if (!address || strnlen(address, BLUETOOTH_ADDRESS_SIZE) != BLUETOOTH_ADDRESS_SIZE - 1)
        return false;
    for (int i = 0; i < BLUETOOTH_ADDRESS_SIZE - 1; i++) {
        char c = address[i];

        if (c >= 'a' && c <= 'f')
            c = (char)(c - 'a' + 'A');
        if (i % 3 == 2 ? c != ':' : !((c >= '0' && c <= '9') || (c >= 'A' && c <= 'F')))
            return false;
        key[i] = c;
    }
    key[BLUETOOTH_ADDRESS_SIZE - 1] = '\0';
    return true;
}

Error bluetooth_text(Database *db, const char *key, const char *field, char *text, size_t size)
{
    char path[BLUETOOTH_KEY_SIZE], whole[128];

    strcpy(path, key);
    strcat(path, "/");
    strcat(path, field);
    text[0] = '\0';

    Error e = res2h_db_get_text(db, path, whole, sizeof whole, NULL);

    if (e == OK)
        strncat(text, whole, size - 1);
    return e;
}
