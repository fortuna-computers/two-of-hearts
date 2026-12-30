#include "bluetooth/peer.h"

#include <stdio.h>
#include <string.h>

#include "utilities/utf8.h"

#define KEY_LENGTH (PEER_KEY_SIZE - 1)

const char *const peer_kind_names[] = { "keyboard", "mouse", "other", NULL };

void peer_write_key(const BluetoothAddress *address, char key[PEER_KEY_SIZE])
{
    const uint8_t *b = address->bytes;

    snprintf(key, PEER_KEY_SIZE, "%02X:%02X:%02X:%02X:%02X:%02X", b[0], b[1], b[2], b[3], b[4], b[5]);
}

static char to_capital(char c)
{
    return c >= 'a' && c <= 'f' ? (char)(c - 'a' + 'A') : c;
}

static bool is_digit(char c)
{
    c = to_capital(c);
    return (c >= '0' && c <= '9') || (c >= 'A' && c <= 'F');
}

bool peer_is_key(const char *key)
{
    for (int i = 0; i < KEY_LENGTH; i++)
        if (i % 3 == 2 ? key[i] != ':' : !is_digit(key[i]))
            return false;
    return key[KEY_LENGTH] == '\0';
}

bool peer_key_matches(const char *key, const char *address, const char **field)
{
    for (int i = 0; i < KEY_LENGTH; i++)
        if (to_capital(key[i]) != address[i])
            return false;
    if (key[KEY_LENGTH] != '\0' && key[KEY_LENGTH] != '/')
        return false;
    *field = key[KEY_LENGTH] ? key + KEY_LENGTH + 1 : "";
    return true;
}

bool peer_same_address(const BluetoothAddress *a, const BluetoothAddress *b)
{
    return a->random == b->random && memcmp(a->bytes, b->bytes, sizeof a->bytes) == 0;
}

void peer_check_name(BluetoothPeer *peer)
{
    if (!memchr(peer->name, '\0', sizeof peer->name) || !utf8_valid(peer->name, strlen(peer->name)))
        memset(peer->name, 0, sizeof peer->name);
}
