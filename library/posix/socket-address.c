/* posix.1: addresses of sockets, between sockaddr_in and the texts of the kernel. */
#include "sockets.h"
#include "network.h"

#include <arpa/inet.h>
#include <stdlib.h>
#include <string.h>

void address_to_text(const struct sockaddr_in *address, char text[NETWORK_ADDRESS_SIZE])
{
    inet_ntop(AF_INET, &address->sin_addr, text, INET_ADDRSTRLEN);

    char *end = text + strlen(text);

    *end++ = ':';
    write_number(end, ntohs(address->sin_port));
}

bool address_from_text(const char *text, struct sockaddr_in *address)
{
    char number[INET_ADDRSTRLEN];
    const char *colon = strrchr(text, ':');

    *address = (struct sockaddr_in){ .sin_family = AF_INET };
    if (!colon || (size_t)(colon - text) >= sizeof number)
        return false;
    memcpy(number, text, (size_t)(colon - text));
    number[colon - text] = '\0';
    address->sin_port = htons((uint16_t)strtoul(colon + 1, NULL, 10));
    return inet_pton(AF_INET, number, &address->sin_addr) == 1;
}

int address_take(const struct sockaddr *from, socklen_t size, struct sockaddr_in *address)
{
    if (size < sizeof *address)
        return failed(EINVAL);
    memcpy(address, from, sizeof *address);
    return address->sin_family == AF_INET ? 0 : failed(EAFNOSUPPORT);
}

int address_give(const struct sockaddr_in *address, struct sockaddr *to, socklen_t *size)
{
    if (*size > INT32_MAX) /* under 0 */
        return failed(EINVAL);
    memcpy(to, address, *size < sizeof *address ? *size : sizeof *address);
    *size = sizeof *address;
    return 0;
}

/* ---- Settings ---- */

Error socket_open_settings(const char *folder, unsigned how, Database **settings)
{
    char path[NETWORK_PATH_SIZE];

    network_entry_path(folder, "settings", path);
    return res2h_db_open(path, how, settings, NULL, 0);
}

bool socket_read_here(Socket *socket)
{
    char text[NETWORK_ADDRESS_SIZE];
    Database *settings;

    if (socket_open_settings(socket->folder, OPEN_READ, &settings) != OK)
        return false;

    struct sockaddr_in here;
    const bool known = res2h_db_get_text(settings, "from", text, sizeof text, NULL) == OK &&
                       address_from_text(text, &here);

    res2h_db_close(settings);
    if (known)
        socket->here = here;
    return known;
}

/* ---- What programs call ---- */

/* Of a local one: its `here` or `there`. */
static int local_name(Socket *socket, const char *which, struct sockaddr *address, socklen_t *size)
{
    char path[LOCAL_PATH_SIZE];

    __lock(socket->lock);
    strcpy(path, which);
    __unlock(socket->lock);
    return local_give_address(path, address, size);
}

static int own_name(Socket *socket, struct sockaddr *address, socklen_t *size)
{
    struct sockaddr_in here;

    if (socket->local)
        return local_name(socket, socket->local->here, address, size);
    __lock(socket->lock);
    socket_look(socket);
    /* That of `bind` may be any address. */
    if (socket->type == SOCK_STREAM && socket->state == SOCKET_CONNECTED && socket_stream(socket))
        socket_read_here(socket);
    here = socket->here;
    if (socket->type == SOCK_DGRAM && socket->state == SOCKET_CONNECTED && here.sin_addr.s_addr == htonl(INADDR_ANY))
        here.sin_addr = interface_address_toward(socket->there.sin_addr); /* the kernel has none for UDP */
    __unlock(socket->lock);
    return address_give(&here, address, size);
}

PUBLIC int getsockname(int number, struct sockaddr *restrict address, socklen_t *restrict size)
{
    Socket *socket = socket_hold(number, NULL);

    if (!socket)
        return -1;

    const int result = own_name(socket, address, size);

    socket_release(socket);
    return result;
}

PUBLIC int getpeername(int number, struct sockaddr *restrict address, socklen_t *restrict size)
{
    Socket *socket = socket_hold(number, NULL);

    if (!socket)
        return -1;
    __lock(socket->lock);
    socket_look(socket);

    const bool is_connected = socket->state == SOCKET_CONNECTED;
    const struct sockaddr_in there = socket->there;

    __unlock(socket->lock);

    const int result = !is_connected   ? failed(ENOTCONN)
                       : socket->local ? local_name(socket, socket->local->there, address, size)
                                       : address_give(&there, address, size);

    socket_release(socket);
    return result;
}
