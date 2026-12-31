/* The network: names, TCP, UDP and ping.
 * Full description: doc/internals/drivers.md */
#ifndef DEVICES_NETWORK_H
#define DEVICES_NETWORK_H

#include <string.h>

#include "driver.h"

typedef struct {
    bool v6;
    uint8_t bytes[16]; /* the first 4 are used in IPv4 */
    uint16_t port;     /* 0 where a port makes no sense */
} NetworkAddress;

typedef struct NetworkConnection NetworkConnection; /* the driver's own: TCP, TCP server or UDP */

typedef struct {
    char name[16]; /* "wifi", "ethernet" */
    bool connected;
    bool automatic; /* gets its addresses from the network (DHCP) */
    NetworkAddress address, gateway, name_server;
    uint8_t prefix; /* size of the local network: 24 is 255.255.255.0 */
} NetworkInterface;

#define NETWORK_NAME_SIZE 64 /* of the computer's name, with the final zero */

typedef enum { NETWORK_KEEPALIVE, NETWORK_NO_DELAY } NetworkOption; /* both 0 or 1 */

/* ---- Filled in by the driver ---- */
typedef struct {
    Driver common;
    Error (*find_address)(Device *, const char *name, void *owner);
    Error (*ping)(Device *, const NetworkAddress *to, unsigned size, void *owner);
    Error (*cancel)(Device *, void *owner);
    Error (*connect)(Device *, const NetworkAddress *from, const NetworkAddress *to, void *owner,
                     NetworkConnection **out);
    Error (*serve)(Device *, const NetworkAddress *at, void *owner, NetworkConnection **out);
    Error (*accept)(Device *, NetworkConnection *server, void *owner, NetworkConnection **out,
                    NetworkAddress *from);
    Error (*open_udp)(Device *, const NetworkAddress *at, void *owner, NetworkConnection **out);
    Error (*send)(Device *, NetworkConnection *, const void *from, size_t size, size_t *sent);
    Error (*receive)(Device *, NetworkConnection *, void *to, size_t size, size_t *got);
    Error (*send_to)(Device *, NetworkConnection *, const NetworkAddress *to, const void *from,
                     size_t size);
    Error (*receive_from)(Device *, NetworkConnection *, NetworkAddress *from, void *to,
                          size_t size, size_t *got);
    Error (*end_sending)(Device *, NetworkConnection *);
    Error (*close)(Device *, NetworkConnection *);
    Error (*local_address)(Device *, NetworkConnection *, NetworkAddress *out);
    Error (*set_option)(Device *, NetworkConnection *, NetworkOption, int value);
    Error (*get_option)(Device *, NetworkConnection *, NetworkOption, int *value);
    Error (*interfaces)(Device *, NetworkInterface *list, unsigned size, unsigned *count);
    Error (*set_interface)(Device *, const NetworkInterface *);

    /* Optional. */
    Error (*find_name)(Device *, const NetworkAddress *, void *owner);
    Error (*set_name)(Device *, const char *name); /* gets only right ones. Forgotten when it stops */
} NetworkDriver;

/* ---- Filled in by the module ---- */
typedef struct {
    DeviceEvents common;
    void (*address_found_event)(Device *, void *owner, Error, const NetworkAddress *list,
                                unsigned count);
    void (*name_found_event)(Device *, void *owner, Error, const char *name);
    void (*ping_event)(Device *, void *owner, Error, uint32_t microseconds);
    void (*connected_event)(Device *, void *owner);
    void (*visitor_event)(Device *, void *owner);
    void (*data_event)(Device *, void *owner);
    void (*room_event)(Device *, void *owner);
    void (*failed_event)(Device *, void *owner, Error);
    void (*interfaces_changed_event)(Device *);
} NetworkEvents;

/* ---- Calls: from the module to the driver ----
 * None waits for the network, and none may be made from inside an event. `owner` is the
 * module's own pointer, given back in each event, so that it knows which connection, search
 * or ping the event is about. `out` is filled in before any event for that connection.
 * Too many connections: ERROR_NO_MEMORY. If the device goes away, its connections go with it:
 * the module doesn't close them. */

/* Looks up the addresses of a name. The answer is an event. Each search needs its own owner. */
static inline Error network_find_address(Device *d, const char *name, void *owner)
{
    return DEVICE_CALL(NetworkDriver, d, find_address, (d, name, owner));
}

/* Optional. The same, for the name of an address. */
static inline Error network_find_name(Device *d, const NetworkAddress *address, void *owner)
{
    return DEVICE_CALL(NetworkDriver, d, find_name, (d, address, owner));
}

/* Sends one ping with `size` bytes of data. The answer is an event. Repeating it, counting
 * and giving up after a while belong to the module or the program. Each needs its own owner. */
static inline Error network_ping(Device *d, const NetworkAddress *to, unsigned size,
                                 void *owner)
{
    return DEVICE_CALL(NetworkDriver, d, ping, (d, to, size, owner));
}

/* Gives up a search or a ping. No event comes for it after this returns. */
static inline Error network_cancel(Device *d, void *owner)
{
    return DEVICE_CALL(NetworkDriver, d, cancel, (d, owner));
}

/* This side's address, in the three calls that open something (`from`, `at`): all bytes 0 is any
 * address of this computer, and port 0 any free one, each by itself. ERROR_BAD_REQUEST if this
 * computer doesn't have the address now, ERROR_NETWORK_PORT_IN_USE if the port is taken. */

/* Starts a TCP connection. Ends with a connected event or a failed event. Until then, sending
 * and receiving give ERROR_NETWORK_TRY_LATER. `from` can be NULL: any address and port. */
static inline Error network_connect(Device *d, const NetworkAddress *from,
                                    const NetworkAddress *to, void *owner,
                                    NetworkConnection **out)
{
    return DEVICE_CALL(NetworkDriver, d, connect, (d, from, to, owner, out));
}

/* Waits for visitors on a TCP port, only those that come to the address `at`.
 * ERROR_NETWORK_PORT_IN_USE, but not because of an old connection of a server that ended a
 * moment ago. */
static inline Error network_serve(Device *d, const NetworkAddress *at, void *owner,
                                  NetworkConnection **out)
{
    return DEVICE_CALL(NetworkDriver, d, serve, (d, at, owner, out));
}

/* Accepts the next visitor of a server: `out` is its connection, `from` who it is.
 * ERROR_NETWORK_TRY_LATER if there is none. */
static inline Error network_accept(Device *d, NetworkConnection *server, void *owner,
                                   NetworkConnection **out, NetworkAddress *from)
{
    return DEVICE_CALL(NetworkDriver, d, accept, (d, server, owner, out, from));
}

/* Opens a UDP port, for sending (also to the whole local network) and receiving. */
static inline Error network_open_udp(Device *d, const NetworkAddress *at, void *owner,
                                     NetworkConnection **out)
{
    return DEVICE_CALL(NetworkDriver, d, open_udp, (d, at, owner, out));
}

/* TCP. Sends or receives as much as is possible now; `sent` and `got` say how much.
 * ERROR_NETWORK_TRY_LATER if that is nothing. Receiving gives OK with `got` 0 when the
 * other side has ended. */
static inline Error network_send(Device *d, NetworkConnection *connection, const void *from,
                                 size_t size, size_t *sent)
{
    return DEVICE_CALL(NetworkDriver, d, send, (d, connection, from, size, sent));
}

static inline Error network_receive(Device *d, NetworkConnection *connection, void *to,
                                    size_t size, size_t *got)
{
    return DEVICE_CALL(NetworkDriver, d, receive, (d, connection, to, size, got));
}

/* UDP. Sends or receives one whole message. If it doesn't fit in `size`, the rest is lost
 * and `got` has its real size. ERROR_NETWORK_TRY_LATER as above. */
static inline Error network_send_to(Device *d, NetworkConnection *connection,
                                    const NetworkAddress *to, const void *from, size_t size)
{
    return DEVICE_CALL(NetworkDriver, d, send_to, (d, connection, to, from, size));
}

static inline Error network_receive_from(Device *d, NetworkConnection *connection,
                                         NetworkAddress *from, void *to, size_t size,
                                         size_t *got)
{
    return DEVICE_CALL(NetworkDriver, d, receive_from, (d, connection, from, to, size, got));
}

/* TCP: "I have nothing more to send". Receiving goes on. */
static inline Error network_end_sending(Device *d, NetworkConnection *connection)
{
    return DEVICE_CALL(NetworkDriver, d, end_sending, (d, connection));
}

/* Ends any connection or server, and returns at once. What was already accepted for sending is
 * still sent; what wasn't read yet is lost. No event comes for it after this returns, and the
 * NetworkConnection is no longer valid. */
static inline Error network_close(Device *d, NetworkConnection *connection)
{
    return DEVICE_CALL(NetworkDriver, d, close, (d, connection));
}

/* This side's address and port. */
static inline Error network_local_address(Device *d, NetworkConnection *connection,
                                          NetworkAddress *out)
{
    return DEVICE_CALL(NetworkDriver, d, local_address, (d, connection, out));
}

/* `value` is 0 or 1. */
static inline Error network_set_option(Device *d, NetworkConnection *connection,
                                       NetworkOption option, int value)
{
    return DEVICE_CALL(NetworkDriver, d, set_option, (d, connection, option, value));
}

static inline Error network_get_option(Device *d, NetworkConnection *connection,
                                       NetworkOption option, int *value)
{
    return DEVICE_CALL(NetworkDriver, d, get_option, (d, connection, option, value));
}

/* Lists the interfaces. Fills at most `size` entries; `count` gets how many exist. */
static inline Error network_interfaces(Device *d, NetworkInterface *list, unsigned size,
                                       unsigned *count)
{
    return DEVICE_CALL(NetworkDriver, d, interfaces, (d, list, size, count));
}

/* Changes the addresses of the interface with this name, or makes them automatic. */
static inline Error network_set_interface(Device *d, const NetworkInterface *interface)
{
    return DEVICE_CALL(NetworkDriver, d, set_interface, (d, interface));
}

/* Can the computer have this name? 1 to 63 letters, digits and hyphens, without a hyphen at either end. */
static inline bool network_name_is_right(const char *name)
{
    static const char right[] = "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-";
    size_t length = strlen(name);

    return length > 0 && length < NETWORK_NAME_SIZE && strspn(name, right) == length && name[0] != '-' &&
           name[length - 1] != '-';
}

/* Optional. The computer's name, told to the router the next time that an interface asks for an
 * address. ERROR_BAD_REQUEST if it isn't right. */
static inline Error network_set_name(Device *d, const char *name)
{
    return network_name_is_right(name) ? DEVICE_CALL(NetworkDriver, d, set_name, (d, name))
                                       : ERROR_BAD_REQUEST;
}

/* ---- Events: from the driver to the module, always from a thread ---- */

/* A search ended. With an error, the list is empty or the name is NULL. Both are valid only
 * during the event. */
static inline void network_address_found_event(Device *d, void *owner, Error error,
                                               const NetworkAddress *list, unsigned count)
{
    DEVICE_EVENT(NetworkEvents, d, address_found_event, (d, owner, error, list, count));
}

static inline void network_name_found_event(Device *d, void *owner, Error error,
                                            const char *name)
{
    DEVICE_EVENT(NetworkEvents, d, name_found_event, (d, owner, error, name));
}

/* The answer to a ping arrived, after this many microseconds. With an error, such as
 * ERROR_NETWORK_UNREACHABLE, nobody could be reached. If no answer ever comes, neither does
 * this event. */
static inline void network_ping_event(Device *d, void *owner, Error error,
                                      uint32_t microseconds)
{
    DEVICE_EVENT(NetworkEvents, d, ping_event, (d, owner, error, microseconds));
}

/* The TCP connection is open. */
static inline void network_connected_event(Device *d, void *owner)
{
    DEVICE_EVENT(NetworkEvents, d, connected_event, (d, owner));
}

/* The next three come for the first visitor or data, and whenever there may be something new
 * after a call answered ERROR_NETWORK_TRY_LATER. They can be a false alarm: the call then
 * answers ERROR_NETWORK_TRY_LATER again. The other side's end counts as data. */

/* Call network_accept. */
static inline void network_visitor_event(Device *d, void *owner)
{
    DEVICE_EVENT(NetworkEvents, d, visitor_event, (d, owner));
}

/* Call network_receive or network_receive_from. */
static inline void network_data_event(Device *d, void *owner)
{
    DEVICE_EVENT(NetworkEvents, d, data_event, (d, owner));
}

/* There is room to send again. */
static inline void network_room_event(Device *d, void *owner)
{
    DEVICE_EVENT(NetworkEvents, d, room_event, (d, owner));
}

/* A TCP connection broke, or couldn't be opened; only network_close is left. A computer that
 * refuses gives ERROR_NETWORK_REFUSED. Never comes for UDP. */
static inline void network_failed_event(Device *d, void *owner, Error error)
{
    DEVICE_EVENT(NetworkEvents, d, failed_event, (d, owner, error));
}

/* An interface was connected, disconnected or got another address. */
static inline void network_interfaces_changed_event(Device *d)
{
    DEVICE_EVENT(NetworkEvents, d, interfaces_changed_event, (d));
}

#endif
