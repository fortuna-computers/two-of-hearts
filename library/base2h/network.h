/* base2h: the network: connections, servers, names and UDP. Full description: doc/developer/b2h-network.md
 *
 * An `address` that is a parameter is a name, such as "example.com", or an address in numbers, such as "10.0.0.5" or
 * "::1". One that is written wrongly is ERROR_BAD_REQUEST. limit_ms is how long it may wait: 0 only tries, FOREVER has
 * no limit. After an error, what was to be opened is NULL. */
#ifndef BASE2H_NETWORK_H
#define BASE2H_NETWORK_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "error.h"
#include "program-types.h" /* Handle */

/* The library exports what is declared from here on, and nothing else of its own. */
#pragma GCC visibility push(default)

typedef struct {
    char address[46]; /* in numbers; IPv6 without brackets */
    uint16_t port;
} B2hAddress;

typedef enum { B2H_CONNECTING, B2H_OPEN, B2H_ENDED, B2H_FAILED } B2hConnectionState;

typedef struct {
    B2hConnectionState state;
    Error error;            /* why it failed; else OK */
    B2hAddress here, there; /* "" and 0 while not known */
} B2hConnectionInfo;

typedef enum { B2H_KEEPALIVE, B2H_NO_DELAY } B2hNetworkOption;

typedef struct B2hConnection B2hConnection;
typedef struct B2hServer B2hServer;
typedef struct B2hUdp B2hUdp;

/* ---- Connections ---- */

/* Waits until it is connected. ERROR_NETWORK_REFUSED, ERROR_NETWORK_NOT_FOUND... After 30 s the kernel gives up, also
 * without a limit: ERROR_TIME_LIMIT. */
Error b2h_network_connect(const char *address, uint16_t port, B2hConnection **connection, uint32_t limit_ms);

/* Doesn't wait: sending and receiving do, and give the reason if it fails. */
Error b2h_network_connect_start(const char *address, uint16_t port, B2hConnection **connection);

/* A connection or a visitor that another program gave with res2h_give, at that path. It is taken, and closed here as any
 * other. ERROR_WRONG_TYPE: what was there isn't such a connection; it was taken, and is closed. */
Error b2h_network_take(const char *path, B2hConnection **connection);

/* Returns when all is on its way. sent, which can be NULL, is how much is, also after an error. */
Error b2h_network_send(B2hConnection *connection, const void *from, size_t size, size_t *sent, uint32_t limit_ms);

/* Waits for the first byte, and gives what there is. got can be NULL. ERROR_STREAM_END: the other side has ended. */
Error b2h_network_receive(B2hConnection *connection, void *to, size_t size, size_t *got, uint32_t limit_ms);

Error b2h_network_info(B2hConnection *connection, B2hConnectionInfo *info);
Error b2h_network_set_option(B2hConnection *connection, B2hNetworkOption option, bool on);

/* The other side reads the end, and can go on sending. */
Error b2h_network_end_sending(B2hConnection *connection);
void b2h_network_close(B2hConnection *connection);

/* For res2h_wait. WAIT_WRITE: connected, or it failed. */
Handle *b2h_network_handle(B2hConnection *connection);

/* ---- Servers ---- */

/* address: one of this computer's, in numbers, or "localhost"; NULL is all of them. ERROR_NETWORK_PORT_IN_USE. */
Error b2h_network_serve(const char *address, uint16_t port, B2hServer **server);

/* The next one who connected, to be closed as any connection. */
Error b2h_network_visitor(B2hServer *server, B2hConnection **visitor, uint32_t limit_ms);
void b2h_network_serve_end(B2hServer *server); /* the visitors that it gave stay */

/* For res2h_wait. WAIT_READ: there is a visitor. */
Handle *b2h_network_serve_handle(B2hServer *server);

/* ---- Names ---- */

/* The addresses of a name, IPv4 first, with port 0. *count is how many are in the list, at most `most`. */
Error b2h_network_addresses(const char *name, B2hAddress *list, int most, int *count, uint32_t limit_ms);

/* ---- UDP ---- */

/* port 0: any free one. Takes 64 KB of memory while it is open. */
Error b2h_udp_open(uint16_t port, B2hUdp **udp);

/* One message, of at most 65,507 bytes. Only to an address in numbers. */
Error b2h_udp_send(B2hUdp *udp, const B2hAddress *to, const void *from, size_t size, uint32_t limit_ms);

/* One message. sender and got can be NULL. ERROR_STREAM_MESSAGE_TOO_LONG: for `size`; it stays, and *got is its
 * length. */
Error b2h_udp_receive(B2hUdp *udp, B2hAddress *sender, void *to, size_t size, size_t *got, uint32_t limit_ms);
void b2h_udp_close(B2hUdp *udp);

/* For res2h_wait. WAIT_READ: there is a message. */
Handle *b2h_udp_handle(B2hUdp *udp);

#pragma GCC visibility pop

#endif
