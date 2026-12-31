#include "net/address.h"

#include <stdio.h>
#include <string.h>

#define GROUPS 8 /* of an IPv6 address, 16 bits each */

/* ---- From text ---- */

/* A number without signs, spaces or zeros before it, up to max. *text goes on after it. */
static bool read_number(const char **text, unsigned max, unsigned *number)
{
    const char *start = *text;

    *number = 0;
    for (; **text >= '0' && **text <= '9'; (*text)++) {
        *number = *number * 10 + (unsigned)(**text - '0');
        if (*number > max)
            return false;
    }
    return *text > start && (*start != '0' || *text == start + 1);
}

/* All of the text, 0 too. */
static bool read_port(const char *text, uint16_t *port)
{
    unsigned number;
    bool right = read_number(&text, UINT16_MAX, &number) && !*text;

    *port = (uint16_t)number;
    return right;
}

bool port_from_text(const char *text, uint16_t *port)
{
    return read_port(text, port) && *port > 0;
}

/* All of the text. */
static bool read_ipv4(const char *text, uint8_t bytes[16])
{
    for (int i = 0; i < 4; i++) {
        unsigned number;

        if ((i > 0 && *text++ != '.') || !read_number(&text, UINT8_MAX, &number))
            return false;
        bytes[i] = (uint8_t)number;
    }
    return !*text;
}

static int hex_digit(char c)
{
    static const char digits[] = "0123456789abcdef";
    const char *found = strchr(digits, c >= 'A' && c <= 'F' ? c - 'A' + 'a' : c);

    return c && found ? (int)(found - digits) : -1;
}

/* One to four digits. */
static bool read_group(const char **text, uint16_t *group)
{
    int count = 0;

    *group = 0;
    for (; hex_digit(**text) >= 0; (*text)++, count++)
        *group = (uint16_t)(*group << 4 | hex_digit(**text));
    return count >= 1 && count <= 4;
}

/* Up to the character `end`, where *text is then. */
static bool read_ipv6(const char **text, char end, uint8_t bytes[16])
{
    uint16_t groups[GROUPS] = { 0 };
    int count = 0, gap = -1; /* gap: how many groups are before the "::" */

    if ((*text)[0] == ':' && (*text)[1] != ':')
        return false;
    while (**text != end) {
        if ((*text)[0] == ':' && (*text)[1] == ':') {
            if (gap >= 0)
                return false;
            gap = count;
            *text += 2;
            continue;
        }
        if (count > 0 && gap != count && *(*text)++ != ':')
            return false;
        if (count == GROUPS || !read_group(text, &groups[count++]))
            return false;
    }
    if (gap < 0 ? count != GROUPS : count == GROUPS)
        return false;
    int after = gap < 0 ? 0 : count - gap;
    for (int i = 0; i < count; i++) {
        int at = i < count - after ? i : GROUPS - count + i;

        bytes[2 * at] = (uint8_t)(groups[i] >> 8);
        bytes[2 * at + 1] = (uint8_t)groups[i];
    }
    return true;
}

static bool is_name(const char *host, size_t length)
{
    static const char right[] = "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-._";

    return length > 0 && length < HOST_SIZE && strspn(host, right) == length;
}

bool host_is_localhost(const char *host)
{
    static const char name[] = "localhost";
    size_t i = 0;

    while (name[i] && (host[i] == name[i] || host[i] == name[i] - 'a' + 'A'))
        i++;
    return !name[i] && !host[i];
}

bool host_is_name(const char *host)
{
    return is_name(host, strlen(host));
}

/* A name or an IPv4 address. */
static bool read_host(const char *text, size_t length, Destination *to)
{
    uint8_t *bytes = to->address.bytes;

    if (!is_name(text, length))
        return false;
    memcpy(to->host, text, length);
    if (host_is_localhost(to->host))
        strcpy(to->host, "127.0.0.1");
    if (read_ipv4(to->host, bytes))
        to->host[0] = '\0';
    else
        memset(bytes, 0, sizeof to->address.bytes); /* the start may have looked like one */
    return true;
}

/* The port can be 0. */
static bool read_destination(const char *text, Destination *to)
{
    NetworkAddress *a = &to->address;

    *to = (Destination){ 0 };
    if (*text == '[') {
        text++;
        a->v6 = true;
        return read_ipv6(&text, ']', a->bytes) && text[1] == ':' && read_port(text + 2, &a->port);
    }
    size_t length = strcspn(text, ":");
    return text[length] && read_port(text + length + 1, &a->port) && read_host(text, length, to);
}

bool destination_from_text(const char *text, Destination *to)
{
    return read_destination(text, to) && to->address.port > 0;
}

bool own_address_from_text(const char *text, NetworkAddress *own)
{
    Destination here;
    bool right = read_destination(text, &here) && !here.host[0];

    *own = here.address;
    return right;
}

bool host_from_text(const char *text, Destination *to)
{
    *to = (Destination){ 0 };
    if (!strchr(text, ':'))
        return read_host(text, strlen(text), to);
    to->address.v6 = true;
    return read_ipv6(&text, '\0', to->address.bytes);
}

/* ---- To text ---- */

static unsigned group_at(const NetworkAddress *a, int i)
{
    return (unsigned)a->bytes[2 * i] << 8 | a->bytes[2 * i + 1];
}

/* The longest row of two or more zeros, which "::" stands for. Without one, start is GROUPS. */
static void find_gap(const NetworkAddress *a, int *start, int *length)
{
    *start = GROUPS;
    *length = 1;
    for (int i = 0, zeros = 0; i < GROUPS; i++) {
        zeros = group_at(a, i) == 0 ? zeros + 1 : 0;
        if (zeros > *length) {
            *length = zeros;
            *start = i + 1 - zeros;
        }
    }
}

static size_t write_ipv6(const NetworkAddress *a, char *text, size_t size)
{
    int gap, zeros;
    size_t used = 0;

    find_gap(a, &gap, &zeros);
    for (int i = 0; i < GROUPS; i++) {
        if (i == gap) {
            used += (size_t)snprintf(text + used, size - used, "::");
            i += zeros - 1;
        } else {
            used += (size_t)snprintf(text + used, size - used, "%s%x",
                                     i > 0 && i != gap + zeros ? ":" : "", group_at(a, i));
        }
    }
    return used;
}

void address_to_text(const NetworkAddress *a, char text[ADDRESS_SIZE])
{
    size_t used = 0;

    if (a->v6) {
        if (a->port)
            text[used++] = '[';
        used += write_ipv6(a, text + used, ADDRESS_SIZE - used);
        if (a->port)
            text[used++] = ']';
    } else {
        used = (size_t)snprintf(text, ADDRESS_SIZE, "%u.%u.%u.%u", a->bytes[0], a->bytes[1],
                                a->bytes[2], a->bytes[3]);
    }
    if (a->port)
        snprintf(text + used, ADDRESS_SIZE - used, ":%u", a->port);
}

bool address_is_this_computer(const NetworkAddress *a)
{
    static const uint8_t loopback[16] = { [15] = 1 };

    return a->v6 ? memcmp(a->bytes, loopback, sizeof loopback) == 0 : a->bytes[0] == 127;
}
