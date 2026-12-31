#include "net/fixed-address.h"

#include <string.h>

const char *const address_keys[] = { "address", "gateway", "name_server", "prefix", NULL };

bool address_is_key(const char *key)
{
    for (const char *const *k = address_keys; *k; k++)
        if (strcmp(*k, key) == 0)
            return true;
    return false;
}

/* NULL: it isn't one of the texts. */
static char *text_of(AddressTexts *texts, const char *key)
{
    if (strcmp(key, "address") == 0)
        return texts->address;
    if (strcmp(key, "gateway") == 0)
        return texts->gateway;
    return strcmp(key, "name_server") == 0 ? texts->name_server : NULL;
}

static void show(const NetworkAddress *from, char text[ADDRESS_SIZE])
{
    static const uint8_t none[sizeof from->bytes];
    NetworkAddress address = *from;

    address.port = 0; /* so that the text has none */
    text[0] = '\0';
    if (memcmp(address.bytes, none, sizeof none) != 0)
        address_to_text(&address, text);
}

void address_texts_show(const NetworkInterface *from, AddressTexts *to)
{
    *to = (AddressTexts){ 0 };
    if (!from)
        return;
    show(&from->address, to->address);
    show(&from->gateway, to->gateway);
    show(&from->name_server, to->name_server);
    to->prefix = from->prefix;
}

Error address_texts_put(AddressTexts *texts, const char *key, const DbValue *value)
{
    char *text = text_of(texts, key);

    if (text) {
        if (value->type != DB_TEXT || strlen(value->text) >= ADDRESS_SIZE)
            return ERROR_BAD_REQUEST;
        strcpy(text, value->text);
        return OK;
    }
    if (strcmp(key, "prefix") != 0)
        return ERROR_NOT_FOUND;
    if (value->type != DB_INT || value->integer < PREFIX_MIN || value->integer > PREFIX_MAX)
        return ERROR_BAD_REQUEST;
    texts->prefix = (unsigned)value->integer;
    return OK;
}

void address_texts_remove(AddressTexts *texts, const char *key)
{
    char *text = text_of(texts, key);

    if (text == texts->address)
        *texts = (AddressTexts){ 0 };
    else if (text)
        text[0] = '\0';
    else if (strcmp(key, "prefix") == 0)
        texts->prefix = 0;
}

Error address_texts_get(const AddressTexts *texts, const char *key, DbValue *value)
{
    const char *text = text_of((AddressTexts *)texts, key);

    if (text)
        return *text ? db_value_set_text(value, text) : ERROR_NOT_FOUND;
    if (strcmp(key, "prefix") != 0 || !texts->prefix)
        return ERROR_NOT_FOUND;
    value->type = DB_INT;
    value->integer = texts->prefix;
    return OK;
}

/* An IPv4 address in numbers. */
static bool read(const char *text, NetworkAddress *to)
{
    static const uint8_t none[4];
    Destination read;

    if (host_is_localhost(text) || !host_from_text(text, &read) || read.host[0] || read.address.v6 ||
        memcmp(read.address.bytes, none, sizeof none) == 0)
        return false;
    *to = read.address;
    return true;
}

const char *address_texts_read(const AddressTexts *from, const char *interface, NetworkInterface *to)
{
    *to = (NetworkInterface){ .prefix = (uint8_t)from->prefix };
    strcpy(to->name, interface);
    if (!read(from->address, &to->address))
        return "address";
    if (from->prefix < PREFIX_MIN || from->prefix > PREFIX_MAX)
        return "prefix";
    if (*from->gateway && !read(from->gateway, &to->gateway))
        return "gateway";
    return *from->name_server && !read(from->name_server, &to->name_server) ? "name_server" : NULL;
}
